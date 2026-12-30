// ssb64_entry.c — SSB64's match-start entrance (sm_start.h, GameModule.entry): every fighter waits unseen in the Entry
// status, then plays its Appear motion (an AObjEvent32 animation, ssb64_anim.c) while its entrance effect (the Mario
// pipe, Fox's Arwing, the Poke Ball ...; presentation, ssb64_vfx.c) plays beside it, one fighter after another, and
// ends standing in Wait (GO comes at tick 240: sm_start.c's shortened countdown).
//
//   tick 0               ftCommonEntrySetStatus: the Entry status (status 5; hidden, a ghost, not moving)
//   the focus variant    drawn at random from 0..2 (ifCommonEntryFocusThread); each fighter in link order (ports) gets
//                        ftCommonAppearSetStatus, the first on tick 0 and the next 22 / 15 / 30 later (the game's own sleeps
//                        of 90 + 22 / 180 + 15 / 150 + 60 trimmed: kFocusStep below; divergence ssb64.start.short-countdown)
//   Appear               120 ticks (Ness: Start 40 + Wait 50 + End 30; Captain Falcon: Start 90 + End 30), the fighter at
//                        its spawn point plus the motion's TransN, facing 0 (the motion turns it), a ghost; the Mario /
//                        Luigi / Fox / DK / Samus / Yoshi models are hidden by the stream until the effect has brought
//                        them (a SetFlags in the TransN-below stream: Clip.game_flags, ssb64_clip_hidden)
//   end                  facing, position and floor line back to the spawn's, Wait.
//
// Everything the entrance changes is sim state of the fighter (the status, the position the motion drives, the schedule)
// and a few cosmetic events (the effects); a harness that never enables the countdown (every trace scenario) never calls
// ssb64_entry_begin and starts with the fighters standing, as before. The camera's zoom on the third focus variant
// (gmCameraSetStatusPlayerZoom) is not reproduced (divergence ssb64.entry.camera).
//
// ref: ssb64 src/ft/ftcommon/ftcommonentry.c, src/if/ifcommon.c:ifCommonEntryAllThread / ifCommonEntryFocusThread
#include <string.h>

#include "ssb64_anim.h"
#include "ssb64_effect.h"
#include "ssb64_game.h"
#include "ssb64_states.h"

// The schedule, trimmed (divergence ssb64.start.short-countdown: the countdown's GO is at 240, not 390). The game's own: the
// Entry thread's first sleep of 90, the focus thread's extra 90 in variant 1, then dIFCommonEntryFocusSleepTics (22 / 15 / 60)
// before the first fighter when fewer than three play and between fighters: the fighters wait unseen in Entry all that time
// (the Appear motions themselves have no idle frames to trim: they are played whole). Here the first fighter's Appear starts on
// tick 0 and the next ones follow 22 / 15 / 30 apart (variant 2's 60 halved: its camera still zooms on each, 30 after its
// Appear), so four fighters are standing by tick 211 in every variant.
// ref: src/if/ifcommon.c dIFCommonEntryFocusSleepTics, ifCommonEntryAllThread, ifCommonEntryFocusThread
static const s32 kFocusStep[3] = { 22, 15, 30 };
#define ENTRY_FIRST 0
// The game's own, for the trace harnesses' recorded match starts (World.countdown_own): ref ifCommonEntryAllThread's sleep,
// ifCommonEntryFocusThread's extra one in variant 1 and dIFCommonEntryFocusSleepTics.
static const s32 kFocusSleep[3] = { 22, 15, 60 };
#define ENTRY_ALL_SLEEP 90
#define ENTRY_FOCUS1_EXTRA_SLEEP 90

enum { NK_MARIO = 0, NK_FOX, NK_DONKEY, NK_SAMUS, NK_LUIGI, NK_LINK, NK_YOSHI, NK_CAPTAIN, NK_KIRBY, NK_PIKACHU, NK_PURIN, NK_NESS };

// The role of a status in an entrance (which status follows it).
enum { AR_COMMON, AR_NESS_START, AR_NESS_WAIT, AR_NESS_END, AR_CAPTAIN_START, AR_CAPTAIN_END };

static s32 fkind_of(const World *w, const Entity *e) { return ssb64_char(w, e)->base.kind; }

// The status of `name` in fighter kind `kind`'s own table, -1 if it has none.
static s32 own_status(s32 kind, const char *name)
{
    if (kind < 0 || kind >= SM_ARRAY_COUNT(kSSB64Specials)) return -1;
    for (s32 k = 0; k < kSSB64Specials[kind].n; k++)
        if (!strcmp(kSSB64Specials[kind].s[k].name, name)) return SSB64_ST_SPECIALSTART + k;
    return -1;
}

// The role of fighter `kind`'s status, or -1 when it is not an Appear status.
static s32 appear_role(s32 kind, s32 status)
{
    if (kind < 0 || kind >= SM_ARRAY_COUNT(kSSB64Specials) || status < SSB64_ST_SPECIALSTART) return -1;
    s32 k = status - SSB64_ST_SPECIALSTART;
    if (k >= kSSB64Specials[kind].n) return -1;
    const char *n = kSSB64Specials[kind].s[k].name;
    if (strncmp(n, "Appear", 6)) return -1;
    if (kind == NK_NESS) {
        if (!strcmp(n, "AppearWait")) return AR_NESS_WAIT;
        return strstr(n, "End") ? AR_NESS_END : AR_NESS_START;
    }
    if (kind == NK_CAPTAIN) return strstr(n, "End") ? AR_CAPTAIN_END : AR_CAPTAIN_START;
    return AR_COMMON;
}

// ref: ftcommonentry.c dFTCommonEntryAppearStatusIDs: the first Appear status by facing
static s32 first_status(s32 kind, s32 lr)
{
    bool r = lr == +1;
    if (kind == NK_NESS || kind == NK_CAPTAIN) return own_status(kind, r ? "AppearRStart" : "AppearLStart");
    return own_status(kind, r ? "AppearR" : "AppearL");
}

// --- the entrance effects (ref: ftCommonAppearSetStatus's switch) ---------------------------------------------

static void appear_effects(World *w, Entity *e, s32 kind)
{
    SSB64Ext *x = ssb64_ext(e);
    Vec3 p = x->entry_pos;
    s32 lr = x->entry_lr;
    switch (kind) {
    case NK_MARIO: case NK_LUIGI: ssb64_fx_at(w, e, SSB64_EFX_ENTRY_DOKAN, p, lr, 0.0F, kind); break;
    case NK_FOX: ssb64_fx_at(w, e, SSB64_EFX_ENTRY_ARWING, p, lr, 0.0F, 0); break;
    case NK_DONKEY: ssb64_fx_at(w, e, SSB64_EFX_ENTRY_TARU, p, lr, 0.0F, 0); break;
    case NK_SAMUS: ssb64_fx_at(w, e, SSB64_EFX_ENTRY_POINT, p, lr, 0.0F, 0); break;
    case NK_LINK:
        ssb64_fx_at(w, e, SSB64_EFX_ENTRY_LINK_WAVE, p, lr, 0.0F, 0);
        ssb64_fx_at(w, e, SSB64_EFX_ENTRY_LINK_BEAM, p, lr, 0.0F, 0);
        break;
    case NK_YOSHI: ssb64_fx_at(w, e, SSB64_EFX_ENTRY_EGG, p, lr, 0.0F, 0); break;
    case NK_KIRBY: ssb64_fx_at(w, e, SSB64_EFX_ENTRY_STAR, p, lr, 0.0F, 0); break;
    case NK_PIKACHU: case NK_PURIN: ssb64_fx_at(w, e, SSB64_EFX_ENTRY_MBALL, p, lr, 0.0F, 0); break;
    case NK_CAPTAIN: ssb64_fx_at(w, e, SSB64_EFX_ENTRY_CAR, p, lr, 0.0F, 0); break;
    default: break;
    }
}

// --- the statuses ---------------------------------------------------------------------------------------------

// The model the stream hides until the entrance effect has brought the fighter (Clip.game_flags).
static void appear_visibility(World *w, Entity *e)
{
    SSB64Ext *x = ssb64_ext(e);
    const Clip *c = world_clip(w, e->anim.clip);
    int stream;
    x->is_invisible = ssb64_clip_hidden(c, x->clip_time, &stream) ? 1 : 0;
}

// ref: ftCommonAppearInitStatusVars (the camera mode and the hidden shadow and tag are presentation)
static void appear_init_vars(World *w, Entity *e)
{
    SSB64Ext *x = ssb64_ext(e);
    x->is_ghost = 1;
    x->is_jostle_ignore = true;
    appear_visibility(w, e);
}

// ref: ftCommonAppearSetStatus
static void appear_set(World *w, Entity *e)
{
    SSB64Ext *x = ssb64_ext(e);
    s32 kind = fkind_of(w, e);
    s32 status = first_status(kind, e->posture.facing);
    if (status < 0) {   // (no Appear status: the fighter's entrance is the Wait it would have had)
        x->entry_active = 0;
        ssb64s_wait_set(w, e);
        return;
    }
    x->entry_pos = e->posture.pos;
    x->entry_rotate = 0;
    x->entry_lr = e->posture.facing;
    e->posture.facing = 0;
    x->entry_floor = e->coll.floor_line;
    if (kind == NK_CAPTAIN && x->entry_lr == -1) x->entry_rotate = 1;
    appear_effects(w, e, kind);
    ssb64s_set_air(e);
    ssb64_set_status(w, e, status, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    appear_init_vars(w, e);
    e->sm.script_flags[0] = e->sm.script_flags[1] = e->sm.script_flags[2] = 0;
}

// The end of the entrance (ref: ftCommonAppearProcUpdate): the facing, position and floor line the fighter came with.
static void appear_end(World *w, Entity *e)
{
    SSB64Ext *x = ssb64_ext(e);
    e->posture.facing = x->entry_lr;
    e->posture.pos = e->posture.pos_prev = x->entry_pos;
    e->coll.floor_line = x->entry_floor;
    x->entry_active = 0;
    ssb64s_wait_set(w, e);
}

// ref: ftCommonAppearUpdateEffects: the motion's flag 1 starts the Poke Ball's rays (Pikachu, Jigglypuff), flag 2 shows
// the shadow (presentation); both are cleared
static void appear_update_effects(World *w, Entity *e)
{
    SSB64Ext *x = ssb64_ext(e);
    s32 kind = fkind_of(w, e);
    if (e->sm.script_flags[1]) {
        if (kind == NK_PIKACHU || kind == NK_PURIN) ssb64_fx_at(w, e, SSB64_EFX_ENTRY_MBALL_RAYS, x->entry_pos, x->entry_lr, 0.0F, 0);
        e->sm.script_flags[1] = 0;
    }
    e->sm.script_flags[2] = 0;
}

// ref: ftNessAppearWaitSetStatus / ftNessAppearEndSetStatus / ftCaptainAppearEndSetStatus
static void appear_chain(World *w, Entity *e, s32 status)
{
    if (status < 0) { appear_end(w, e); return; }
    ssb64_set_status(w, e, status, 0.0F, 1.0F, SSB64_PRESERVE_EFFECT | SSB64_PRESERVE_COLANIM);
    appear_init_vars(w, e);
}

static void appear_update(World *w, Entity *e)
{
    SSB64Ext *x = ssb64_ext(e);
    s32 kind = fkind_of(w, e);
    appear_update_effects(w, e);
    appear_visibility(w, e);
    if (S64_ANIM_FRAME(e) > 0.0F) return;
    switch (appear_role(kind, e->sm.id)) {
    case AR_NESS_START: appear_chain(w, e, own_status(NK_NESS, "AppearWait")); break;
    case AR_NESS_WAIT: appear_chain(w, e, own_status(NK_NESS, x->entry_lr == +1 ? "AppearREnd" : "AppearLEnd")); break;
    case AR_CAPTAIN_START: appear_chain(w, e, own_status(NK_CAPTAIN, x->entry_lr == +1 ? "AppearREnd" : "AppearLEnd")); break;
    default: appear_end(w, e); break;
    }
}

// ref: ftCommonAppearProcPhysics: the spawn point plus the motion's TransN (turned half way round for Captain Falcon's
// left-facing car entrance)
static void appear_physics(World *w, Entity *e)
{
    (void)w;
    SSB64Ext *x = ssb64_ext(e);
    e->posture.pos.y = x->entry_pos.y + x->transn.y;
    if (x->entry_rotate) {
        e->posture.pos.x = x->entry_pos.x - x->transn.x;
        e->posture.pos.z = x->entry_pos.z - x->transn.z;
        e->posture.rot.y = 3.1415927F;   // F_CST_DTOR32(180.0F)
    } else {
        e->posture.pos.x = x->entry_pos.x + x->transn.x;
        e->posture.pos.z = x->entry_pos.z + x->transn.z;
    }
}

// Entry (status 5): hidden at the spawn point until the focus thread's turn (ref: ifCommonEntryFocusThread).
static void entry_update(World *w, Entity *e)
{
    SSB64Ext *x = ssb64_ext(e);
    if ((s32)w->tick >= x->entry_start) appear_set(w, e);
}

static const StateDef kEntryState = { "Entry", SSB64_ST_ENTRY, -1, entry_update, NULL, NULL, NULL };

bool ssb64_entering(const World *w, const Entity *e)
{
    (void)w;
    return ((const SSB64Ext *)e->game_ext)->entry_active != 0;
}

const StateDef *ssb64_entry_common_state(s32 status) { return status == SSB64_ST_ENTRY ? &kEntryState : NULL; }

// One StateDef per Appear status id (native_id): the table's shape needs one per (kind, status), so the ids the
// fighters share (220..251) are shared too; the role comes from the fighter's own table at run time (appear_update).
#define AP(id) [(id) - SSB64_ST_SPECIALSTART] = { "Appear", id, -1, appear_update, NULL, appear_physics, NULL }
static const StateDef kAppearStates[32] = {
    AP(220), AP(221), AP(222), AP(223), AP(224), AP(225), AP(226), AP(227), AP(228), AP(229),
    AP(250), AP(251),
};

const StateDef *ssb64_entry_state(s32 fkind, s32 status)
{
    if (appear_role(fkind, status) < 0) return NULL;
    s32 k = status - SSB64_ST_SPECIALSTART;
    return k >= 0 && k < SM_ARRAY_COUNT(kAppearStates) && kAppearStates[k].name ? &kAppearStates[k] : NULL;
}

// GameModule.entry: ref ftCommonEntrySetStatus, and the schedule ifCommonEntryAllThread / ifCommonEntryFocusThread
// make (when this fighter's Appear status begins).
void ssb64_entry_begin(World *w, Entity *e)
{
    SSB64Ext *x = ssb64_ext(e);
    // the match's fighters: how many (pl_count + cp_count), and this one's place among the SSB64 ones (the focus thread
    // walks the fighter link in port order)
    s32 count = 0, order = 0, first = -1;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *o = &w->entities[i];
        if (o->kind != SM_KIND_FIGHTER || o->fighter.role != SM_BODY_LEADER) continue;
        count++;
        if (o->game != e->game) continue;
        if (o == e) continue;
        if (i < entity_index(w, e)) {
            order++;
            if (first < 0) first = i;
        }
    }
    if (first >= 0) x->entry_focus = ssb64_ext(&w->entities[first])->entry_focus;
    else x->entry_focus = (u8)rng_gameplay(w, entity_index(w, e), "entry_focus", 3);   // syUtilsRandIntRange(3)
    s32 id = x->entry_focus < 3 ? x->entry_focus : 0;
    if (w->countdown_own) {   // the game's own schedule (a recorded match start: World.countdown_own)
        s32 first_tick = ENTRY_ALL_SLEEP + (id == 1 ? ENTRY_FOCUS1_EXTRA_SLEEP : 0) + (count < 3 ? kFocusSleep[id] : 0);
        x->entry_start = (s32)w->tick + first_tick + order * kFocusSleep[id];
    } else {
        // (a mixed match brings every fighter in at once: World.entry_together)
        x->entry_start = (s32)w->tick + ENTRY_FIRST + (w->entry_together ? 0 : order * kFocusStep[id]);
    }
    x->entry_active = 1;
    ssb64_set_status(w, e, SSB64_ST_ENTRY, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    x->is_invisible = 1;   // ftCommonEntrySetStatus: invisible, no shadow, a ghost, no player tag
    x->is_ghost = 1;
    x->is_jostle_ignore = true;
}
