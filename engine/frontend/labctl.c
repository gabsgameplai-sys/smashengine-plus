// labctl.c — lab mode's local state and commit policy (labctl.h).
#include "labctl.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "brawl_fighters.h"
#include "brawl_game.h"
#include "melee_game.h"

bool lab_slider_step(LabSlider *s, bool active, bool typing, f32 value, f32 pointer_px, double now)
{
    bool commit = false;
    if (!s->has_sent) s->sent = value, s->has_sent = true;   // the first sight of a slider is its starting value, not an edit
    if (active) {
        if (!s->was_active) s->still_since = now, s->last_px = pointer_px;
        if (fabsf(pointer_px - s->last_px) >= LAB_SETTLE_PX) s->still_since = now;
        s->last_px = pointer_px;
        // settled while held (a drag, not typing): the value can be tried without letting go
        if (!typing && value != s->sent && now - s->still_since >= LAB_SETTLE_S) commit = true;
    } else if (s->was_active) {
        if (value != s->sent) commit = true;   // released (or the typed entry ended)
    } else {
        s->sent = value;   // idle: follow what the room says (another player's commit, a revert)
    }
    if (commit) s->sent = value;
    s->was_active = active;
    return commit;
}

bool lab_push(LabCtl *l, u32 key, u32 owner, f32 value)
{
    for (s32 i = 0; i < l->nq; i++)
        if (l->q[i].key == key && l->q[i].owner == owner) {
            l->q[i].value = value;
            return true;
        }
    if (l->nq >= LAB_QUEUE) return false;
    l->q[l->nq++] = (LabCommit){ key, owner, value };
    return true;
}

s32 lab_drain(LabCtl *l, LabSink sink, void *user)
{
    s32 taken = 0;
    while (taken < l->nq && sink(user, l->q[taken].key, l->q[taken].owner, l->q[taken].value)) taken++;
    if (taken) memmove(l->q, l->q + taken, (size_t)(l->nq - taken) * sizeof l->q[0]);
    l->nq -= taken;
    return taken;
}

bool lab_save_pack(PackStore *store, const SmPack *base, const ParamState *edits, const char *name, char *note, size_t notelen, u64 *hash_out)
{
    if (!store || !packstore_user_dir(store)[0]) return snprintf(note, notelen, "no folder to keep packs in"), false;
    if (!name || !name[0]) return snprintf(note, notelen, "give the pack a name"), false;
    if (!(base && base->n) && !(edits && edits->n)) return snprintf(note, notelen, "nothing to save: no edits and no pack"), false;
    SmPack p;
    if (!sm_pack_copy(&p, base)) return snprintf(note, notelen, "out of memory"), false;
    snprintf(p.name, sizeof p.name, "%s", name);
    if (edits) sm_pack_fold(&p, edits);
    char path[PACKLIB_PATH], err[160];
    bool ok = packlib_save(packstore_user_dir(store), &p, name, path, err, sizeof err);
    if (ok && hash_out) *hash_out = sm_pack_hash(&p);
    sm_pack_free(&p);
    if (!ok) return snprintf(note, notelen, "%s", err), false;
    packstore_rescan(store);
    snprintf(note, notelen, "saved: %s", path);
    return true;
}

void lab_attr_range(f32 shipped, bool is_count, f32 *lo, f32 *hi)
{
    if (is_count) {
        *lo = 0.0F;
        *hi = shipped * 2.0F < 4.0F ? 4.0F : shipped * 2.0F;
        if (*hi > 16.0F) *hi = 16.0F;
        return;
    }
    if (shipped >= 0.0F) {
        *lo = 0.0F;
        *hi = shipped * 3.0F < 1.0F ? 1.0F : shipped * 3.0F;
    } else {
        *lo = shipped * 3.0F;
        *hi = 0.0F;
    }
    if (*hi > 1000.0F) *hi = 1000.0F;
    if (*lo < -1000.0F) *lo = -1000.0F;
}

void lab_int_range(s32 shipped, s32 floor_lo, s32 floor_hi, s32 *lo, s32 *hi)
{
    if (floor_lo >= 0) {
        s32 top = shipped * 3 < 20 ? 20 : shipped * 3;
        *lo = floor_lo;
        *hi = top > floor_hi ? floor_hi : top;
    } else {
        s32 mag = shipped < 0 ? -shipped : shipped;
        s32 span = mag * 2 < 128 ? 128 : mag * 2;
        *lo = shipped - span < floor_lo ? floor_lo : shipped - span;
        *hi = shipped + span > floor_hi ? floor_hi : shipped + span;
    }
    if (shipped < *lo) *lo = shipped;   // (the shipped value is always on the slider)
    if (shipped > *hi) *hi = shipped;
}

// --- the Recent tab (labctl.h) ---

static const char *game_tag(u32 g)
{
    static const char *const k[] = { "?", "ssb64", "melee", "brawl", "sm4sh", "ult" };   // (a pair's halves: SM_GAME_*, sm_assets.h)
    return g < sizeof k / sizeof k[0] ? k[g] : "?";
}

bool lab_recent_describe(SmParamId id, char *name, size_t namelen, char *owner, size_t ownerlen, u32 *key, u32 *commit_owner)
{
    const u32 game = sm_param_game(id), own = sm_param_owner(id), table = sm_param_table(id), index = sm_param_index(id);
    *key = 0, *commit_owner = 0;
    snprintf(owner, ownerlen, "%s", own == SM_PARAM_COMMON ? "" : "?");
    if (game == SM_PARAM_GAME_ENGINE) {
        for (u32 sym = 1; sym < SM_P_COUNT; sym++)
            if (sm_param_engine_id(sym, own) == id) {
                snprintf(name, namelen, "%s", kSmParams[sym].name);
                if (own != SM_PARAM_COMMON) snprintf(owner, ownerlen, "%s>%s", game_tag(own >> 8), game_tag(own & 0xFF));
                *key = sym, *commit_owner = own;
                return true;
            }
        snprintf(name, namelen, "engine %08x", (unsigned)index);
        return false;
    }
    if (game == SM_PARAM_GAME_MELEE) {
        const SmParamKeySpace *ks = sm_param_keyspace(table);
        u32 k = SM_PK(table, index);
        if (table == SM_PK_MELEE_EXT) {   // a special attribute: named from the fighter's table, not editable yet (no key space)
            if (!melee_ext_field_name(own, index, name, namelen)) snprintf(name, namelen, "melee.ext.0x%x", (unsigned)index);
            const SmParamKeySpace *ak = sm_param_keyspace(SM_PK_MELEE_ATTR);
            if (!ak || !ak->owner_name || !ak->owner_name(own, owner, ownerlen)) snprintf(owner, ownerlen, "%04x", (unsigned)own);
            return false;
        }
        if (!ks || !ks->name || !ks->name(index, name, namelen)) {
            snprintf(name, namelen, "melee %u.%x", (unsigned)table, (unsigned)index);
            if (table == SM_PK_MELEE_ATTR) snprintf(name, namelen, "melee.attr.0x%x", (unsigned)index);
        }
        if (!ks || !ks->owner_name || !ks->owner_name(own, owner, ownerlen)) snprintf(owner, ownerlen, "%04x", (unsigned)own);
        f32 probe = 0.0F;
        if (!ks || sm_param_validate(k, &probe) != SM_PC_OK) return false;   // (a field the sim takes no edit for)
        *key = k, *commit_owner = own;
        return true;
    }
    if (game == SM_PARAM_GAME_SSB64) {   // a game's own key spaces (ssb64_tune.h): the attribute and move arguments, all editable
        const SmParamKeySpace *ks = sm_param_keyspace(table);
        const u32 k = SM_PK(table, index);
        if (!ks || !ks->name || !ks->name(index, name, namelen)) snprintf(name, namelen, "ssb64 %u.%x", (unsigned)table, (unsigned)index);
        if (!ks || !ks->owner_name || !ks->owner_name(own, owner, ownerlen)) snprintf(owner, ownerlen, "%04x", (unsigned)own);
        f32 probe = 0.0F;
        if (!ks || sm_param_validate(k, &probe) != SM_PC_OK) return false;
        *key = k, *commit_owner = own;
        return true;
    }
    if (game == SM_PARAM_GAME_SM4SH) {   // Smash 4's fighter parameters, common parameters and hitbox arguments (sm4sh_tune.c)
        const SmParamKeySpace *ks = sm_param_keyspace(table);
        const u32 k = SM_PK(table, index);
        if (!ks || !ks->name || !ks->name(index, name, namelen)) snprintf(name, namelen, "sm4sh %u.%x", (unsigned)table, (unsigned)index);
        if (own != SM_PARAM_COMMON && (!ks || !ks->owner_name || !ks->owner_name(own, owner, ownerlen))) snprintf(owner, ownerlen, "%04x", (unsigned)own);
        f32 probe = 0.0F;
        if (!ks || sm_param_validate(k, &probe) != SM_PC_OK) return false;
        *key = k, *commit_owner = own;
        return true;
    }
    if (game == SM_PARAM_GAME_ULTIMATE) {   // (ult_tune.h: the key spaces SM_PK_ULT_FP / _VL / _MOVE are the recorder's tables; owner = the fighter's kind)
        const SmParamKeySpace *ks = sm_param_keyspace(table);
        const u32 k = SM_PK(table, index);
        if (!ks || !ks->name || !ks->name(index, name, namelen)) snprintf(name, namelen, "ult %u.%x", (unsigned)table, (unsigned)index);
        if (!ks || !ks->owner_name || !ks->owner_name(own, owner, ownerlen)) snprintf(owner, ownerlen, "%04x", (unsigned)own);
        f32 probe = 0.0F;
        if (!ks || sm_param_validate(k, &probe) != SM_PC_OK) return false;
        *key = k, *commit_owner = own;
        return true;
    }
    if (game == SM_PARAM_GAME_BRAWL) {
        // The recorder's tables 0 / 1 are the IC-Basic floats / ints, table 2 the move arguments; the commit key spaces are brawl_tune.c's.
        // (table SM_PK_BRAWL_TIME: a motion's timing keys, noted under their own space and index)
        u32 space = table == 0 ? SM_PK_BRAWL_IC_F : table == 1 ? SM_PK_BRAWL_IC_I : table == SM_PK_BRAWL_TIME ? SM_PK_BRAWL_TIME : SM_PK_BRAWL_MOVE,
            kidx = index;
        if (table == SM_PARAM_T_MOVE) kidx = brawl_tune_move_key(index);
        const SmParamKeySpace *ks = sm_param_keyspace(space);
        if (!ks || !ks->owner_name || !ks->owner_name(own, owner, ownerlen)) snprintf(owner, ownerlen, "%04x", (unsigned)own);
        if (table == SM_PARAM_T_MOVE && kidx == 0xFFFFFFFFu) {   // an argument of another kind of event: named by its place, not editable
            snprintf(name, namelen, "brawl.move.%x.arg%u%s", (unsigned)(sm_param_move_slot(index) << 3), (unsigned)sm_param_move_arg(index),
                     sm_param_move_lane(index) == SM_PARAM_MOVE_LANE_HI ? ".hi" : sm_param_move_lane(index) == SM_PARAM_MOVE_LANE_LO ? ".lo" : "");
            return false;
        }
        if (!ks || !ks->name || !ks->name(kidx, name, namelen)) snprintf(name, namelen, "brawl.ic.%s%u", table == 0 ? "f" : "i", (unsigned)index);
        f32 probe = 0.0F;
        const u32 k = SM_PK(space, kidx);
        if (!ks || sm_param_validate(k, &probe) != SM_PC_OK) return false;   // (a read the sim takes no edit for: state, a count loaded once)
        *key = k, *commit_owner = own;
        return true;
    }
    snprintf(name, namelen, "%016llx", (unsigned long long)id);
    return false;
}
