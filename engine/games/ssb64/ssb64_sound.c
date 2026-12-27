// ssb64_sound.c — SSB64's sounds as cosmetic events (see ssb64_sound.h).
//
// Everything here only emits (sim_emit), keeps the handles' held bits and draws rng_cosmetic: no
// gameplay state is read back from it, so the traces are unchanged (research/ssb64/divergences.toml
// ssb64.audio.smash_voice_rng).
#include "ssb64_sound.h"

#include "gen/ssb64_data.h"
#include "ssb64_game.h"

static void emit(World *w, Entity *e, u32 id, u32 slot, u32 flags, u32 balance)
{
    u32 a[SSB64_SFX_NARGS] = { id, slot, flags, balance };
    sim_emit(w, e, SSB64_EV_SFX, a, SSB64_SFX_NARGS);
}

static bool is_fighter(const Entity *e) { return e && e->kind == SM_KIND_FIGHTER; }

// func_800269C0 returns NULL for an id past the scripts: nothing plays, and a handle stays empty.
static bool valid(u32 id) { return (id & 0xFFFF) < SSB64_FGM_NONE; }

static void stop(World *w, Entity *e, u32 mask)
{
    if (!is_fighter(e)) return;
    SSB64Ext *x = ssb64_ext(e);
    mask &= x->sfx_slots;
    if (!mask) return;
    x->sfx_slots &= (u8)~mask;
    u32 a[1] = { mask };
    sim_emit(w, e, SSB64_EV_SFX_STOP, a, 1);
}

// Start `id` into a handle: the handle then names it (or nothing, when the id isn't a script).
static void play_slot(World *w, Entity *e, u32 id, u32 slot, u32 flags)
{
    SSB64Ext *x = ssb64_ext(e);
    if (valid(id)) {
        x->sfx_slots |= (u8)(1u << slot);
        emit(w, e, id & 0xFFFF, slot, flags, SSB64_BALANCE_NONE);
    } else {
        x->sfx_slots &= (u8)~(1u << slot);
    }
}

void ssb64_sfx_play_global(World *w, u32 id)
{
    u32 a[SSB64_SFX_NARGS] = { id & 0xFFFF, SSB64_SLOT_NONE, 0, SSB64_BALANCE_NONE };
    if (valid(id)) sim_emit_game(w, SM_GAME_SSB64, SSB64_EV_SFX, a, SSB64_SFX_NARGS);
}

void ssb64_sfx_play(World *w, Entity *e, u32 id)
{
    if (valid(id)) emit(w, e, id & 0xFFFF, SSB64_SLOT_NONE, 0, SSB64_BALANCE_NONE);
}

// ref: lbcommon.c:lbCommonMakePositionFGM: balance = 64 - clamp((s32)(x / 8000 * 60), -60, 60)
static u32 balance_of(f32 x)
{
    s32 b = (s32)((x / 8000.0F) * 60.0F);
    if (b > 60) b = 60;
    if (b < -60) b = -60;
    return (u32)(64 - b);
}

// ref: ftparam.c:ftParamPlayVoice: the handle names the new voice; the last one plays on unnamed.
void ssb64_sfx_voice(World *w, Entity *e, u32 id)
{
    if (is_fighter(e)) play_slot(w, e, id, SSB64_SLOT_VOICE, SSB64_SFX_F_VOICE);
}

// ref: ftparam.c:ftParamStopVoice
void ssb64_sfx_stop_voice(World *w, Entity *e) { stop(w, e, 1u << SSB64_SLOT_VOICE); }

// ref: ftparam.c:ftParamPlayLoopSFX: only while no loop sound is held
static void play_loop(World *w, Entity *e, u32 id, u32 flags)
{
    if (!is_fighter(e) || (ssb64_ext(e)->sfx_slots & (1u << SSB64_SLOT_LOOP))) return;
    play_slot(w, e, id, SSB64_SLOT_LOOP, flags);
}

// ref: ftparam.c:ftParamStopLoopSFX
void ssb64_sfx_stop_loop(World *w, Entity *e) { stop(w, e, 1u << SSB64_SLOT_LOOP); }

// Every sound the fighter holds (the results sandbox's taunt cancel: a real taunt can't be interrupted, so the game never stops its voice by a status change).
void ssb64_sfx_stop_all(World *w, Entity *e) { stop(w, e, 0xFFu); }

// ref: ftmain.c:ftMainSetStatus: ftParamStopLoopSFX unless FTSTATUS_PRESERVE_LOOPSFX
void ssb64_sfx_status_change(World *w, Entity *e, u32 preserve)
{
    if (!(preserve & SSB64_PRESERVE_LOOPSFX)) ssb64_sfx_stop_loop(w, e);
}

// ref: ftmain.c:ftMainParseMotionEvent, ops nFTMotionEventPlayFGM .. PlaySmashVoice. The motion
// script's fast-forward skips them (ftMainUpdateMotionEventsForward): the caller doesn't call this
// then. fp->is_muted (a 1P-mode state) is never set here.
bool ssb64_sfx_script_op(World *w, Entity *e, u32 word)
{
    u32 op = word >> 26, id = word & 0x3FFFFFF;
    switch (op) {
    case 14:   // PlayFGM
        ssb64_sfx_play(w, e, id);
        return true;
    case 15:   // PlayLoopSFXStoreInfo
        play_loop(w, e, id, 0);
        return true;
    case 16:   // StopLoopSFX
        ssb64_sfx_stop_loop(w, e);
        return true;
    case 17:   // PlayVoiceStoreInfo: fighters that have a voice (attr->is_have_voice)
        if (is_fighter(e) && ATTR(w, e, is_have_voice)) ssb64_sfx_voice(w, e, id);
        return true;
    case 18:   // PlayLoopVoiceStoreInfo: a voice on the loop handle (it stops with the status)
        if (is_fighter(e) && ATTR(w, e, is_have_voice)) play_loop(w, e, id, SSB64_SFX_F_VOICE);
        return true;
    case 19:   // PlayFGMStoreInfo: the swing, which a hit cuts (fp->p_sfx)
        if (is_fighter(e)) play_slot(w, e, id, SSB64_SLOT_SWING, 0);
        return true;
    case 20: { // PlaySmashVoice: attr->smash_sfx[syUtilsRandIntRange(3)], drawn from the cosmetic stream
        if (!is_fighter(e)) return true;
        u32 k = rng_cosmetic(w, 3);
        u32 v = FTAttributes_smash_sfx(ssb64_attr(w, e), (int)k);
        if (valid(v)) {
            ssb64_ext(e)->sfx_slots |= (u8)(1u << SSB64_SLOT_VOICE);
            emit(w, e, v, SSB64_SLOT_VOICE, SSB64_SFX_F_VOICE | SSB64_SFX_F_RANDOM, SSB64_BALANCE_NONE);
        } else {
            ssb64_ext(e)->sfx_slots &= (u8)~(1u << SSB64_SLOT_VOICE);
        }
        return true;
    }
    default:
        return false;
    }
}

// ref: ftmain.c:dFTMainHitCollisionFGMs [fgm_kind][fgm_level] (punch, kick, coin, burn, shock, slash,
// fan, bat)
static const u16 kHitFGM[8][3] = {
    { 40, 38, 37 }, { 34, 32, 31 }, { 216, 216, 216 }, { 28, 27, 25 },
    { 24, 23, 22 }, { 263, 262, 261 }, { 51, 51, 51 }, { 38, 37, 52 },
};

// ref: ftmain.c:ftMainPlayHitSFX
void ssb64_sfx_hit(World *w, Entity *atk, u32 game)
{
    if (!is_fighter(atk)) return;
    stop(w, atk, 1u << SSB64_SLOT_SWING);
    u32 kind = (game >> 4) & 0xF, level = game & 0xF;
    if (kind >= 8 || level >= 3) return;
    u32 id = kHitFGM[kind][level];
    emit(w, atk, id, SSB64_SLOT_NONE, SSB64_SFX_F_HIT, balance_of(atk->posture.pos.x));
}

bool ssb64_sfx_hit_kind(World *w, Entity *e, u32 kind, u32 level)
{
    if (!e || kind >= 8 || level >= 3) return false;
    emit(w, e, kHitFGM[kind][level], SSB64_SLOT_NONE, SSB64_SFX_F_HIT, balance_of(e->posture.pos.x));
    return true;
}

void ssb64_sfx_stop_swing(World *w, Entity *atk) { stop(w, atk, 1u << SSB64_SLOT_SWING); }

bool ssb64_sfx_hit_id(World *w, Entity *e, u32 id)
{
    if (!e || !valid(id)) return false;
    emit(w, e, id & 0xFFFF, SSB64_SLOT_NONE, SSB64_SFX_F_HIT, balance_of(e->posture.pos.x));
    return true;
}

// ref: ftcommondamage.c:ftCommonDamageInitDamageVars: attr->damage_sfx when the hitstun reaches
// FTCOMMON_DAMAGE_FIGHTER_DAMAGEVOICE_MIN (80) and the fighter has one, or when the caller forces it
// (the throws' full release)
void ssb64_sfx_damage(World *w, Entity *e, s32 hitstun_tics, bool force)
{
    if (!is_fighter(e)) return;
    u32 id = FTAttributes_damage_sfx(ssb64_attr(w, e));
    bool normal = (f32)hitstun_tics >= 80.0F && id != SSB64_FGM_NONE;
    // (a forced call comes after the launch's own and plays it where the rule didn't)
    if ((force ? !normal : normal) && valid(id)) emit(w, e, id, SSB64_SLOT_NONE, SSB64_SFX_F_VOICE, SSB64_BALANCE_NONE);
}

// ref: ftcommondead.c:ftCommonDeadInitStatusVars (the two KO voices) and Dead{Down,Left,Right}SetStatus
// (nSYAudioFGMDeadExplodeL off the bonus stages), through ftCommonDeadAddDeadSFXSoundQueue
void ssb64_sfx_dead(World *w, Entity *e)
{
    if (!is_fighter(e)) return;
    DataPtr a = ssb64_attr(w, e);
    for (int i = 0; i < 2; i++) {
        u32 id = FTAttributes_dead_fgm_ids(a, i);
        if (valid(id)) emit(w, e, id, SSB64_SLOT_NONE, SSB64_SFX_F_VOICE, SSB64_BALANCE_NONE);
    }
    ssb64_sfx_play(w, e, SSB64_FGM_DEAD_EXPLODE_L);
}

// ref: ftcommondead.c:ftCommonDeadUpStarSetStatus / DeadUpFallSetStatus (func_800269C0_275C0(attr->deadup_sfx))
void ssb64_sfx_deadup(World *w, Entity *e)
{
    if (!is_fighter(e)) return;
    u32 id = FTAttributes_deadup_sfx(ssb64_attr(w, e));
    if (valid(id)) emit(w, e, id, SSB64_SLOT_NONE, SSB64_SFX_F_VOICE, SSB64_BALANCE_NONE);
}

// ref: ftcommondata.c:dFTCommonDataDownBounceSFX (by nFTKind: Mario .. Ness)
void ssb64_sfx_downbounce(World *w, Entity *e)
{
    static const u16 kBounce[12] = { 303, 300, 298, 307, 303, 302, 308, 299, 301, 305, 306, 304 };
    if (!is_fighter(e)) return;
    s32 k = ssb64_char(w, e)->base.kind;
    ssb64_sfx_play(w, e, k >= 0 && k < 12 ? kBounce[k] : kBounce[0]);
}
