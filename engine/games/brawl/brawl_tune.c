// brawl_tune.c — lab-mode parameter commits for Brawl (research/ui/modes_and_transitions.md "Balance config and lab mode").
//
// What a commit can change, as three key spaces of sm_param.h (the commit's key is SM_PK(space, index), its owner the fighter's ftKind, or
// SM_PARAM_COMMON for a common parameter, or SM_PARAM_OWNER_ALL for every owner):
//
//   SM_PK_BRAWL_IC_F  an IC-Basic float, index = its IC number: the fighter's attributes (3001..3116, the k-th float of its attribute
//                     block, claim brawl.ic.attr-order), its specials' constants (4000..4295), the common parameters (2002..2041
//                     soCommonParam, 3117..3498 ftCommonParam).
//   SM_PK_BRAWL_IC_I  an IC-Basic int: attributes 23001..23029 (less 23014, a node index, and 23026, the throw flags), the common
//                     parameters 22001..22005 / 23030..23170, the specials' counts 24000..24079.
//   SM_PK_BRAWL_MOVE  one argument of a hitbox command (06 00 Offensive Collision, 06 15 Special, 06 2C Bump; 06 01 Change Hitbox
//                     Damage): damage, angle, weight / growth / base knockback, shield damage, size, offsets, trip rate, hitlag and
//                     SDI multipliers, the rehit rate. Index = event slot << 4 | argument (the event's byte offset in its
//                     moveset's data / 8, as the recorder names it); the owner is the fighter whose archive holds the event (Fighter.pac's:
//                     SM_PARAM_COMMON). An event several moves run is one parameter: editing it changes all of them.
//   SM_PK_BRAWL_TIME  a subaction's motion timing: knots on its animation frames and the clock's multiplier up to each (below, "motion
//                     timing"); the owner is the fighter. What a Frame Speed Modifier event does, without editing the script.
//
// Not tunable here, by design: the values the game copies out of the data when a fighter is loaded (the absorber, reflector and cliff
// shapes, the ECB, the jump and glide blocks, a fighter's article parameters, the character constants IC 23180..: they are read once,
// so a commit could not reach them), and hitboxes a fighter's code makes without a script event (a throw's, an item's).
//
// The game's data is never written. An IC read asks brawl_tune_f / _i for the value (nothing committed: the value unchanged); a hitbox
// event's arguments are patched as a copy before the event runs (brawl_tune_args). Both look only at World.params (the commits) and the
// match's pack, so a rollback that restores the table restores what every read sees.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_article_int.h"
#include "brawl_fighters.h"
#include "brawl_game.h"
#include "brawl_script.h"
#include "sm_pack.h"
#include "sm_param.h"

enum { SPF_N = 296, SPI_N = 80 };
_Static_assert(SPF_N == sizeof(((BrawlChar *)0)->spf) / sizeof(f32), "spf size");
_Static_assert(SPI_N == sizeof(((BrawlChar *)0)->spi) / sizeof(s32), "spi size");

// --- which IC numbers are tunable -------------------------------------------------------------------------------------------------

// The fighter's own (owner = its kind) or common (owner = SM_PARAM_COMMON) float IC numbers.
static bool ic_f_own(u32 ic) { return (ic >= 3001 && ic < 3117) || (ic >= 4000 && ic < 4000 + SPF_N); }
static bool ic_f_common(u32 ic) { return (ic >= 3117 && ic < 3117 + 382) || (ic >= 2002 && ic < 2042); }
static bool ic_f_ok(u32 ic) { return ic_f_own(ic) || ic_f_common(ic); }

static bool ic_i_own(u32 ic) { return (ic >= 23001 && ic < 23030 && ic != 23014 && ic != 23026) || (ic >= 24000 && ic < 24000 + SPI_N); }
static bool ic_i_common(u32 ic) { return (ic >= 23030 && ic < 23030 + 141) || (ic >= 22001 && ic < 22006); }
static bool ic_i_ok(u32 ic) { return ic_i_own(ic) || ic_i_common(ic); }

// What sim safety allows, from the key alone: a float is finite and within +-100000 (the data's values run to a few hundred; the lab
// panel offers narrower ranges around the shipped one); an int is a whole number within +-100000.
static bool ic_f_check(u32 ic, f32 *v)
{
    if (!ic_f_ok(ic)) return false;
    if (*v > 100000.0F) *v = 100000.0F;
    if (*v < -100000.0F) *v = -100000.0F;
    return true;
}

static bool ic_i_check(u32 ic, f32 *v)
{
    if (!ic_i_ok(ic)) return false;
    if (*v > 100000.0F) *v = 100000.0F;
    if (*v < -100000.0F) *v = -100000.0F;
    *v = (f32)(s32)(*v + (*v < 0.0F ? -0.5F : 0.5F));
    return true;
}

// --- names ------------------------------------------------------------------------------------------------------------------------

// The attribute block's fields by IC number, the way the loader counts them (brawl_match.c: every S32 is the next int, any other the next float).
typedef struct AttrNames {
    const SmFieldDesc *f[117];   // [ic - 3000]
    const char *fl[117];         // the BrawlCrate label
    const SmFieldDesc *i[30];    // [ic - 23000]
    const char *il[30];
} AttrNames;

static const AttrNames *attr_names(void)
{
    static AttrNames t;
    static bool done;
    if (done) return &t;
    u32 nf = 1, ni = 1;
    for (int k = 0; k < SM_ARRAY_COUNT(kBrawlAttrFields); k++) {
        if (kBrawlAttrFields[k].kind == SM_FIELD_S32) {
            if (ni < SM_ARRAY_COUNT(t.i)) t.i[ni] = &kBrawlAttrFields[k], t.il[ni] = kBrawlAttrLabels[k], ni++;
        } else if (nf < SM_ARRAY_COUNT(t.f)) {
            t.f[nf] = &kBrawlAttrFields[k], t.fl[nf] = kBrawlAttrLabels[k], nf++;
        }
    }
    done = true;
    return &t;
}

static const char *ic_label(u32 ic)
{
    for (int k = 0; k < SM_ARRAY_COUNT(kBrawlIcLabels); k++)
        if ((u32)kBrawlIcLabels[k].ic == ic) return kBrawlIcLabels[k].label;
    return "";
}

// "brawl.attr.<field>" for an attribute with a field, else "brawl.ic.<f|i><number>".
static bool ic_name(bool is_int, u32 ic, char *out, size_t cap)
{
    if (is_int ? !ic_i_ok(ic) : !ic_f_ok(ic)) return false;
    const AttrNames *t = attr_names();
    const SmFieldDesc *d = NULL;
    if (!is_int && ic >= 3001 && ic < 3117) d = t->f[ic - 3000];
    if (is_int && ic >= 23001 && ic < 23030) d = t->i[ic - 23000];
    if (d) snprintf(out, cap, "brawl.attr.%s", d->name);
    else snprintf(out, cap, "brawl.ic.%c%u", is_int ? 'i' : 'f', (unsigned)ic);
    return true;
}

static bool ic_index(bool is_int, const char *name, u32 *ic)
{
    const AttrNames *t = attr_names();
    if (!strncmp(name, "brawl.attr.", 11)) {
        for (u32 k = 1; k < (is_int ? 30u : 117u); k++) {
            const SmFieldDesc *d = is_int ? t->i[k] : t->f[k];
            u32 n = (is_int ? 23000u : 3000u) + k;
            if (d && !strcmp(d->name, name + 11) && (is_int ? ic_i_ok(n) : ic_f_ok(n))) return *ic = n, true;
        }
        return false;
    }
    if (strncmp(name, "brawl.ic.", 9) || name[9] != (is_int ? 'i' : 'f')) return false;
    char *end;
    unsigned long n = strtoul(name + 10, &end, 10);
    if (end == name + 10 || *end || n >= (1ul << 24)) return false;
    if (is_int ? !ic_i_ok((u32)n) : !ic_f_ok((u32)n)) return false;
    char again[48];   // (an attribute with a field has only that name)
    ic_name(is_int, (u32)n, again, sizeof again);
    if (strncmp(again, "brawl.ic.", 9)) return false;
    return *ic = (u32)n, true;
}

static bool icf_name(u32 i, char *o, size_t c) { return ic_name(false, i, o, c); }
static bool ici_name(u32 i, char *o, size_t c) { return ic_name(true, i, o, c); }
static bool icf_index(const char *n, u32 *i) { return ic_index(false, n, i); }
static bool ici_index(const char *n, u32 *i) { return ic_index(true, n, i); }

static bool owner_name(u32 kind, char *out, size_t cap)
{
    if (kind == SM_PARAM_COMMON) return snprintf(out, cap, "common"), true;
    for (int i = 0; i < BRAWL_NFIGHTERS; i++)
        if ((u32)kBrawlFighters[i].kind == kind) return snprintf(out, cap, "%s", kBrawlFighters[i].name), true;
    return false;
}

static bool owner_index(const char *text, u32 *kind)
{
    if (!strcmp(text, "common")) return *kind = SM_PARAM_COMMON, true;
    for (int i = 0; i < BRAWL_NFIGHTERS; i++)
        if (!strcmp(kBrawlFighters[i].name, text)) return *kind = (u32)kBrawlFighters[i].kind, true;
    return false;
}

// --- hitbox arguments -------------------------------------------------------------------------------------------------------------

enum { T_DAMAGE, T_ANGLE, T_WKB, T_KBG, T_SHIELD, T_BKB, T_SIZE, T_X, T_Y, T_Z, T_TRIP, T_HITLAG, T_SDI, T_REHIT, T_N };

// An argument's slot: its position in the event, the lane of a packed word (0 whole, 1 high, 2 low 16 bits) and whether its value is
// a scalar (the word is the value x 60000: brawl_hit.c set_hitbox) or a whole number; the floor under a malformed commit.
static const struct { const char *name; u8 arg, lane; bool scalar; f32 lo, hi; } kT[T_N] = {
    { "damage", 1, 0, false, -1023.0F, 1023.0F },       { "angle", 2, 0, false, -1.0F, 511.0F },
    { "weight_kb", 3, 1, false, 0.0F, 1000.0F },        { "kb_growth", 3, 2, false, 0.0F, 1000.0F },
    { "shield_damage", 4, 1, false, -1000.0F, 1000.0F }, { "base_kb", 4, 2, false, 0.0F, 1000.0F },
    { "size", 5, 0, true, 0.0F, 200.0F },               { "x_offset", 6, 0, true, -200.0F, 200.0F },
    { "y_offset", 7, 0, true, -200.0F, 200.0F },        { "z_offset", 8, 0, true, -200.0F, 200.0F },
    { "trip", 9, 0, true, -10.0F, 10.0F },              { "hitlag_mul", 10, 0, true, 0.0F, 20.0F },
    { "sdi_mul", 11, 0, true, 0.0F, 20.0F },            { "rehit", 13, 0, false, 0.0F, 255.0F },
};

// The hitbox commands: 06 00, 06 15 (with the rehit rate), 06 2C, and 06 01 (Change Hitbox Damage: its one literal is damage).
static bool is_hitbox_set(u32 fc) { return fc == 0x0600 || fc == 0x0615 || fc == 0x062C; }

bool brawl_tune_hitbox_slot(u32 fc, u32 arg, u32 lane, u32 *pslot, bool *scalar)
{
    if (!is_hitbox_set(fc) && fc != 0x0601) return false;
    for (u32 t = 0; t < T_N; t++) {
        if (kT[t].arg != arg || kT[t].lane != lane) continue;
        if (fc == 0x0601 && t != T_DAMAGE) return false;
        if (t == T_REHIT && fc != 0x0615) return false;
        *pslot = t, *scalar = kT[t].scalar;
        return true;
    }
    return false;
}

// Key index = slot << 4 | argument slot (19 bits of event slot: moveset data up to 4 MB; a bigger offset is not tunable).
enum { MOVE_SLOT_BITS = 19 };
static u32 move_index(u32 slot, u32 t) { return slot << 4 | t; }

u32 brawl_tune_move_key(u32 ri)
{
    u32 slot = sm_param_move_slot(ri), lane = sm_param_move_lane(ri), arg = sm_param_move_arg(ri);
    if (!(ri & 0x80u) || (ri >> 30) || slot >= (1u << MOVE_SLOT_BITS)) return 0xFFFFFFFFu;
    for (u32 t = 0; t < T_N; t++)
        if (kT[t].arg == arg && kT[t].lane == lane) return move_index(slot, t);
    return 0xFFFFFFFFu;
}

static bool move_check(u32 index, f32 *v)
{
    u32 t = index & 15u;
    if (t >= T_N) return false;
    if (*v < kT[t].lo) *v = kT[t].lo;
    if (*v > kT[t].hi) *v = kT[t].hi;
    if (!kT[t].scalar) *v = (f32)(s32)(*v + (*v < 0.0F ? -0.5F : 0.5F));   // a whole number
    return true;
}

// "brawl.move.<event offset, hex>.<argument>"
static bool move_name(u32 index, char *out, size_t cap)
{
    u32 t = index & 15u;
    if (t >= T_N || (index >> 23)) return false;
    snprintf(out, cap, "brawl.move.%x.%s", (unsigned)(((index >> 4) & ((1u << MOVE_SLOT_BITS) - 1)) << 3), kT[t].name);
    return true;
}

static bool move_index_of(const char *name, u32 *index)
{
    if (strncmp(name, "brawl.move.", 11)) return false;
    const char *p = name + 11;
    char *end;
    unsigned long off = strtoul(p, &end, 16);
    if (end == p || *end != '.' || (off & 7) || (off >> 3) >= (1ul << MOVE_SLOT_BITS)) return false;
    for (u32 t = 0; t < T_N; t++)
        if (!strcmp(end + 1, kT[t].name)) return *index = move_index((u32)(off >> 3), t), true;
    return false;
}

static bool lookup(const World *w, u32 key, u32 owner, f32 *out)
{
    if (w->params.n && sm_param_committed(&w->params, key, owner, out)) return true;
    const SmPack *pk = sim_ofc(w)->pack;
    return pk && pk->n && sm_pack_find(pk, key, owner, out);
}

// Presentation only (never read by a step): the data's value of each move argument a commit has patched, noted as the event ran, so the
// panel can show it next to the edit. A key is the commit's, an owner its owner.
static struct { u32 key, owner; f32 ship; } s_ship[1024];

static void note_shipped(u32 key, u32 owner, f32 ship)
{
    u32 h = (key * 2654435761u ^ owner * 40503u) >> 8 & 1023u;
    for (u32 i = 0; i < 1024; i++, h = (h + 1) & 1023u)
        if (s_ship[h].key == key && s_ship[h].owner == owner) return (void)(s_ship[h].ship = ship);
        else if (!s_ship[h].key) return (void)(s_ship[h].key = key, s_ship[h].owner = owner, s_ship[h].ship = ship);
}

static bool find_shipped(u32 key, u32 owner, f32 *ship)
{
    u32 h = (key * 2654435761u ^ owner * 40503u) >> 8 & 1023u;
    for (u32 i = 0; i < 1024 && s_ship[h].key; i++, h = (h + 1) & 1023u)
        if (s_ship[h].key == key && s_ship[h].owner == owner) return *ship = s_ship[h].ship, true;
    return false;
}

static s32 round_s32(f32 v) { return (s32)(v + (v < 0.0F ? -0.5F : 0.5F)); }

const u32 *brawl_tune_args(const World *w, const Entity *e, u32 op, const u32 *args, u32 nargs, u32 *buf)
{
    if ((op != BRAWL_SOP_HITBOX && op != BRAWL_SOP_HITBOX_MOD) || nargs < 4 || nargs > BRAWL_TUNE_ARGS || args[1] == BRAWL_NO_TARGET) return args;
    const u32 fc = args[0] >> 16;
    if (!is_hitbox_set(fc) && fc != 0x0601) return args;
    const BrawlChar *c = e->kind == SM_KIND_ARTICLE ? brawl_art_char(w, e) : brawl_char(w, e);
    if (!c) return args;
    const u32 owner = args[1] & BRAWL_SRC_COMMON ? SM_PARAM_COMMON : (u32)c->base.kind & 0xFFFF, slot = args[1] & BRAWL_SRC_SLOT;
    if (slot >= (1u << MOVE_SLOT_BITS)) return args;
    const u32 np = (nargs - 2) / 2;
    bool patched = false;
    for (u32 t = 0; t < T_N; t++) {
        u32 ps, a = kT[t].arg;
        bool sc;
        if (a >= np || !brawl_tune_hitbox_slot(fc, a, kT[t].lane, &ps, &sc) || ps != t) continue;
        const u32 type = args[2 + 2 * a], v = args[3 + 2 * a];
        if (type != 0 && type != 1) continue;   // a variable
        f32 val;
        if (!lookup(w, SM_PK(SM_PK_BRAWL_MOVE, move_index(slot, t)), owner, &val)) continue;
        if (sm_param_on) {
            f32 sv = kT[t].lane == 0 ? (f32)(s32)v : kT[t].lane == 1 ? (f32)(s16)(v >> 16) : (f32)(s16)(v & 0xFFFF);
            note_shipped(SM_PK(SM_PK_BRAWL_MOVE, move_index(slot, t)), owner, kT[t].scalar ? sv / 60000.0F : sv);
        }
        u32 nv;
        if (kT[t].scalar) nv = (u32)round_s32(val * 60000.0F);
        else if (kT[t].lane == 0) nv = (u32)round_s32(val);
        else if (kT[t].lane == 1) nv = (v & 0xFFFFu) | (u32)(round_s32(val) & 0xFFFF) << 16;
        else nv = (v & 0xFFFF0000u) | (u32)(round_s32(val) & 0xFFFF);
        if (!patched) memcpy(buf, args, nargs * sizeof *buf), patched = true;
        buf[3 + 2 * a] = nv;
    }
    return patched ? buf : args;
}

// --- motion timing (SM_PK_BRAWL_TIME) -----------------------------------------------------------------------------------------------
// A move's timing in Brawl is its subaction's animation clock: the main and "other" scripts count animation frames (a timer drops by
// the frame's rate), the motion ends when the animation does, and a Frame Speed Modifier (04 07) changes the clock for all of them at
// once. A timing key does what a frame speed modifier would, without editing the script: up to four knots on the subaction's frames,
// each with the multiplier the clock runs at from the knot before it (frame 0 for the first) up to it; past the last knot the clock is
// the script's own. Every event keeps its frame and its order (nothing is moved past anything else), the animation stays in step with
// the hitboxes, and the multiplier applies on top of whatever rate the script or the status sets. A knot is crossed exactly: a step that
// would pass one stops there and spends the rest of the tick at the next segment's multiplier, so a segment of F frames at F / T lasts T
// ticks (research/rules/pm_lite_fighters/METHOD.md: the generator rounds the multiplier up so f32 never lands a hair short of a knot).
//
// Names: "brawl.time.<subaction, hex>.f1" .. ".f4" (a knot's frame, 0..1000) and ".m1" .. ".m4" (the multiplier, 0.05..20), with the
// fighter as the owner ("brawl.time.50.m1@fox"); "brawl.time.p<subaction>..." for Project+'s own archive. A multiplier without its knot
// runs to the motion's end (a lone m1 is a uniform speed for the whole subaction: the lab panel's simplest edit). With the recorder on,
// the keys a motion is timed by are noted (recorder table SM_PK_BRAWL_TIME, index = the key's), m1 at 1 when it has none.
//
// The earlier-hitbox shift, "brawl.time.<subaction>.h" (frames, 0..TIME_SHIFT_MAX, whole): the subaction's main-thread hitbox events (06 00 /
// 06 15 / 06 2C and their changes and removals: BRAWL_SOP_HITBOX and _HITBOX_MOD) run that many animation frames before their own, everything
// else at its frame (brawl_psa.c hb_shift). For what the clock cannot reach: an event at frame F > 0 can never come on the subaction's
// first tick, which runs frame 0's events only (Melee's frame-1 shine: research/rules/pm_lite_fighters/METHOD.md section 3).
enum { TIME_KNOTS = 4, TIME_SUB_BITS = 12, TIME_SHIFT = 2 * TIME_KNOTS, TIME_SHIFT_MAX = 10 };

static bool time_check(u32 index, f32 *v)
{
    const u32 field = index & 15u;
    if (field > TIME_SHIFT || ((index >> 4) & 0x7FFFFu) >= (1u << TIME_SUB_BITS)) return false;
    if (field == TIME_SHIFT) {
        *v = *v < 0.0F ? 0.0F : *v > (f32)TIME_SHIFT_MAX ? (f32)TIME_SHIFT_MAX : (f32)(s32)(*v + 0.5F);
        return true;
    }
    const f32 lo = field & 1 ? 0.05F : 0.0F, hi = field & 1 ? 20.0F : 1000.0F;
    if (*v < lo) *v = lo;
    if (*v > hi) *v = hi;
    return true;
}

static bool time_name(u32 index, char *out, size_t cap)
{
    const u32 field = index & 15u, sub = (index >> 4) & 0x7FFFFu;
    if (field > TIME_SHIFT || sub >= (1u << TIME_SUB_BITS)) return false;
    if (field == TIME_SHIFT) snprintf(out, cap, "brawl.time.%x.h", (unsigned)sub);
    else snprintf(out, cap, "brawl.time.%x.%c%u", (unsigned)sub, field & 1 ? 'm' : 'f', (unsigned)(field / 2 + 1));
    return true;
}

static bool time_index_of(const char *name, u32 *index)
{
    if (strncmp(name, "brawl.time.", 11)) return false;
    const char *p = name + 11;
    char *end;
    unsigned long sub = strtoul(p, &end, 16);
    if (end == p || *end != '.' || sub >= (1ul << TIME_SUB_BITS)) return false;
    const char kind = end[1];
    if (kind == 'h' && !end[2]) {
        *index = (u32)sub << 4 | TIME_SHIFT;
        return true;
    }
    if ((kind != 'f' && kind != 'm') || end[2] < '1' || end[2] > '0' + TIME_KNOTS || end[3]) return false;
    *index = (u32)sub << 4 | (u32)(end[2] - '1') * 2 | (kind == 'm');
    return true;
}

f32 brawl_tune_motion_step(const World *w, const Entity *e, f32 frame)
{
    const BrawlExt *x = brawl_cext(e);
    const f32 rate = x->rate;
    const BrawlChar *c = brawl_char(w, e);
    if (x->motion < 0 || x->motion >= (1 << TIME_SUB_BITS) || !c || rate <= 0.0F) return rate;
    const u32 owner = (u32)c->base.kind & 0xFFFF, base = (u32)x->motion << 4;
    f32 knot[TIME_KNOTS], mul[TIME_KNOTS];
    u32 n = 0;
    for (; n < TIME_KNOTS; n++) {
        const bool hk = lookup(w, SM_PK(SM_PK_BRAWL_TIME, base | 2 * n), owner, &knot[n]);
        const bool hm = lookup(w, SM_PK(SM_PK_BRAWL_TIME, base | (2 * n + 1)), owner, &mul[n]);
        if (!hm) mul[n] = 1.0F;
        if (!hk && !hm) break;
        if (!hk) knot[n] = 1e30F;   // (a multiplier without its knot: to the motion's end; a lone m1 times the whole subaction)
        if (n && knot[n] <= knot[n - 1]) break;   // (knots must rise: the rest are ignored)
        if (sm_param_on) {   // (lab mode's Recent list: the keys this motion is timed by)
            sm_param_note(sm_param_id(SM_PARAM_GAME_BRAWL, owner, SM_PK_BRAWL_TIME, base | (2 * n + 1)), (u32)w->tick, mul[n]);
            if (hk) sm_param_note(sm_param_id(SM_PARAM_GAME_BRAWL, owner, SM_PK_BRAWL_TIME, base | 2 * n), (u32)w->tick, knot[n]);
        }
        if (!hk) {
            n++;
            break;
        }
    }
    if (!n) {
        if (sm_param_on) sm_param_note(sm_param_id(SM_PARAM_GAME_BRAWL, owner, SM_PK_BRAWL_TIME, base | 1), (u32)w->tick, 1.0F);
        return rate;
    }
    // spend the tick: at each segment's speed up to its knot, past the last knot at the script's own rate
    f32 f = frame, left = 1.0F;
    for (u32 k = 0; k < n && left > 0.0F; k++) {
        if (f >= knot[k]) continue;
        const f32 r = rate * mul[k], step = r * left;
        if (f + step <= knot[k]) return f + step - frame;
        left -= (knot[k] - f) / r;
        f = knot[k];
    }
    return left > 0.0F ? f + rate * left - frame : f - frame;
}

f32 brawl_tune_hit_shift(const World *w, const Entity *e)
{
    const BrawlExt *x = brawl_cext(e);
    const BrawlChar *c = brawl_char(w, e);
    if (x->motion < 0 || x->motion >= (1 << TIME_SUB_BITS) || !c) return 0.0F;
    const u32 owner = (u32)c->base.kind & 0xFFFF, index = (u32)x->motion << 4 | TIME_SHIFT;
    f32 s;
    if (!lookup(w, SM_PK(SM_PK_BRAWL_TIME, index), owner, &s)) s = 0.0F;
    if (sm_param_on) sm_param_note(sm_param_id(SM_PARAM_GAME_BRAWL, owner, SM_PK_BRAWL_TIME, index), (u32)w->tick, s);
    return s < 0.0F ? 0.0F : s > (f32)TIME_SHIFT_MAX ? (f32)TIME_SHIFT_MAX : s;
}

// --- IC reads ---------------------------------------------------------------------------------------------------------------------

f32 brawl_tune_f(const World *w, u32 owner, s32 ic, f32 shipped)
{
    f32 v;
    if (ic < 0 || !ic_f_ok((u32)ic)) return shipped;
    if (lookup(w, SM_PK(SM_PK_BRAWL_IC_F, (u32)ic), owner, &v)) return v;
    // the rule.* multipliers of a fighter's attribute (research/rules/knobs.md): traction (IC 3004, every friction that reads it) and the
    // ground speed a jump keeps (IC 3014); a direct brawl.ic.f* entry above wins, the sentinel 1 keeps the shipped value
    if (owner != SM_PARAM_COMMON && (ic == 3004 || ic == 3014)) {
        f32 m = brawl_rule_f(w, ic == 3004 ? SM_P_RULE_TRACTION_MUL : SM_P_RULE_JUMP_MOMENTUM_MUL);
        if (m != 1.0F) return shipped * m;
    }
    return shipped;
}

f32 brawl_rule_value(const World *w, u32 sym)
{
    f32 v;
    if (!lookup(w, sym, SM_PARAM_GAME_BRAWL, &v)) return sm_rule_f(sym, SM_PARAM_GAME_BRAWL, (u32)w->tick);
    if (sm_param_on) sm_param_note(sm_param_engine_id(sym, SM_PARAM_GAME_BRAWL), (u32)w->tick, v);
    return v;
}

// The rule.* knobs (research/rules/knobs.md) that are a common int of Brawl's data: a pack's rule answers the read unless the pack
// or an edit names the IC itself. With neither (the sentinel) the shipped value stays.
static u32 ic_rule(s32 ic)
{
    switch (ic) {
    case 23050: return SM_P_RULE_LEDGE_REGRAB_FRAMES;       // Frames between Ledgegrabs
    case 23051: return SM_P_RULE_LEDGE_INTANGIBLE_FRAMES;   // Ledge Invincibility
    case 23052: return SM_P_RULE_TECH_WINDOW;               // Tech Window
    case 23053: return SM_P_RULE_TECH_LOCKOUT;              // Tech Fail Window
    case 22001: return SM_P_RULE_METEOR_ANGLE_MIN;          // Lower angle threshold for meteor smash range
    case 22002: return SM_P_RULE_METEOR_ANGLE_MAX;          // Upper angle threshold for meteor smash range
    case 23031: return SM_P_RULE_DASH_TURN_WINDOW;          // Dash/Turn Input Window (the flick's frames: Dash's and Turn's terms)
    case 23032: return SM_P_RULE_DASH_DANCE_WINDOW;         // Dashdance window (Dash's turn back while its frame <= this)
    case 23078: return SM_P_RULE_POWERSHIELD_WINDOW;        // Powershield Window (Guard_On's RA-Basic 1)
    default: return 0;
    }
}

s32 brawl_tune_i(const World *w, u32 owner, s32 ic, s32 shipped)
{
    f32 v;
    if (ic < 0 || !ic_i_ok((u32)ic)) return shipped;
    if (lookup(w, SM_PK(SM_PK_BRAWL_IC_I, (u32)ic), owner, &v)) return round_s32(v);
    u32 r = owner == SM_PARAM_COMMON ? ic_rule(ic) : 0;
    return r ? brawl_rule_i(w, r, shipped) : shipped;
}

f32 brawl_spf(const World *w, const BrawlChar *c, s32 i)
{
    f32 v = c->spf[i];
    if (brawl_tune_active(w)) v = brawl_tune_f(w, (u32)c->base.kind & 0xFFFF, 4000 + i, v);
    if (sm_param_on) sm_param_note(sm_param_id(SM_PARAM_GAME_BRAWL, (u32)c->base.kind & 0xFFFF, 0, (u32)(4000 + i)), (u32)w->tick, v);
    return v;
}

// --- the Brawl fighters tab ---------------------------------------------------------------------------------------------------------

bool brawl_tune_fighter(const World *w, const Entity *e, u32 *kind, const char **name)
{
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_BRAWL) return false;
    const BrawlChar *c = brawl_char(w, e);
    u32 k = (u32)c->base.kind;
    if (!owner_name(k, NULL, 0)) return false;
    *kind = k, *name = c->base.name;
    return true;
}

static void add_row(BrawlTuneRow *out, u32 *n, u32 cap, const World *w, u32 owner, bool is_int, u32 ic, f32 shipped, const char *label)
{
    static char names[512][40];   // (the tab draws one fighter at a time: names live until the next call)
    if (*n >= cap || *n >= 512) return;
    BrawlTuneRow *r = &out[*n];
    ic_name(is_int, ic, names[*n], sizeof names[*n]);
    r->name = names[*n], r->label = label, r->is_int = is_int;
    r->key = SM_PK(is_int ? SM_PK_BRAWL_IC_I : SM_PK_BRAWL_IC_F, ic);
    r->shipped = shipped;
    f32 v;
    r->now = lookup(w, r->key, owner, &v) ? v : shipped;
    (*n)++;
}

u32 brawl_tune_rows(const World *w, const Entity *e, BrawlTuneRow *out, u32 cap)
{
    u32 kind, n = 0;
    const char *nm;
    if (!brawl_tune_fighter(w, e, &kind, &nm)) return 0;
    const BrawlChar *c = brawl_char(w, e);
    const AttrNames *t = attr_names();
    for (u32 ic = 3001; ic < 3117; ic++)
        if (t->f[ic - 3000]) add_row(out, &n, cap, w, kind, false, ic, c->icf[ic - 3000], t->fl[ic - 3000]);
    for (u32 ic = 23001; ic < 23030; ic++)
        if (ic_i_ok(ic) && t->i[ic - 23000]) add_row(out, &n, cap, w, kind, true, ic, (f32)c->ici[ic - 23000], t->il[ic - 23000]);
    for (u32 k = 0; k < SPF_N; k++)
        if (c->spf[k] != 0.0F) add_row(out, &n, cap, w, kind, false, 4000 + k, c->spf[k], ic_label(4000 + k));
    for (u32 k = 0; k < SPI_N; k++)
        if (c->spi[k] != 0) add_row(out, &n, cap, w, kind, true, 24000 + k, (f32)c->spi[k], ic_label(24000 + k));
    return n;
}

void brawl_tune_register(void)
{
    static const SmParamKeySpace icf = { ic_f_check, icf_name, icf_index, owner_name, owner_index };
    static const SmParamKeySpace ici = { ic_i_check, ici_name, ici_index, owner_name, owner_index };
    static const SmParamKeySpace move = { move_check, move_name, move_index_of, owner_name, owner_index };
    static const SmParamKeySpace time = { time_check, time_name, time_index_of, owner_name, owner_index };
    sm_param_keyspace_register(SM_PK_BRAWL_TIME, &time);
    sm_param_keyspace_register(SM_PK_BRAWL_IC_F, &icf);
    sm_param_keyspace_register(SM_PK_BRAWL_IC_I, &ici);
    sm_param_keyspace_register(SM_PK_BRAWL_MOVE, &move);
}

u32 brawl_tune_move_recorder_index(u32 ki)
{
    const u32 t = (ki & 15u) < T_N ? ki & 15u : 0;
    return sm_param_move_index((ki >> 4) & ((1u << MOVE_SLOT_BITS) - 1), kT[t].lane, kT[t].arg) | 0x80u;
}

bool brawl_tune_shipped(const World *w, u32 key, u32 owner, f32 *ship, bool *whole, f32 *lo, f32 *hi)
{
    const u32 space = key >> SM_PK_SHIFT, idx = key & 0xFFFFFFu;
    if (space == SM_PK_BRAWL_TIME) {   // (a multiplier's own value is 1, the script's clock; a knot has none: the editor starts it at 0)
        if ((idx & 15u) == TIME_SHIFT) {   // (the hitbox shift: none; whole frames)
            *ship = 0.0F, *whole = true, *lo = 0.0F, *hi = (f32)TIME_SHIFT_MAX;
            return true;
        }
        const bool m = idx & 1u;
        *ship = m ? 1.0F : 0.0F, *whole = !m, *lo = m ? 0.05F : 0.0F, *hi = m ? 20.0F : 1000.0F;
        return (idx & 15u) < 2 * TIME_KNOTS;
    }
    if (space == SM_PK_BRAWL_MOVE) {
        if ((idx & 15u) >= T_N) return false;
        *whole = !kT[idx & 15u].scalar, *lo = kT[idx & 15u].lo, *hi = kT[idx & 15u].hi;
        return find_shipped(key, owner, ship);
    }
    const bool is_int = space == SM_PK_BRAWL_IC_I;
    if (!is_int && space != SM_PK_BRAWL_IC_F) return false;
    if (is_int ? !ic_i_ok(idx) : !ic_f_ok(idx)) return false;
    *whole = is_int, *lo = -100000.0F, *hi = 100000.0F;
    if (owner == SM_PARAM_COMMON) {
        *ship = is_int ? (f32)brawl_ici_shipped(w, (s32)idx) : brawl_icf_shipped(w, (s32)idx);
        return true;
    }
    for (s32 i = 0; i < w->nentities; i++) {   // a fighter of that kind in the match
        const Entity *e = &w->entities[i];
        u32 kind;
        const char *nm;
        if (!brawl_tune_fighter(w, e, &kind, &nm) || kind != owner) continue;
        const BrawlChar *c = brawl_char(w, e);
        if (!is_int) *ship = idx < 4000 ? c->icf[idx - 3000] : c->spf[idx - 4000];
        else *ship = (f32)(idx < 24000 ? c->ici[idx - 23000] : c->spi[idx - 24000]);
        return true;
    }
    return false;
}
