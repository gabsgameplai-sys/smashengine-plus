// melee_sound.c — Melee's sounds as cosmetic events (see melee_sound.h).
//
// Everything here only emits (sim_emit) and draws rng_cosmetic: no gameplay state is read back,
// so the traces are unchanged by it (research/melee/divergences.toml melee.audio.rng).
#include "melee_sound.h"

#include "gen/melee_data.h"
#include "melee_game.h"
#include "sm_data.h"

static const u8 kTrackBase[] = { MSFX_TR_VOICE, MSFX_TR_2A, MSFX_TR_SWING, MSFX_TR_42, MSFX_TR_4E, MSFX_TR_5A,
                                 MSFX_TR_72, MSFX_TR_7E };

s32 melee_sfx_track_bit(u32 track)
{
    for (s32 i = 0; i < (s32)SM_ARRAY_COUNT(kTrackBase); i++)
        if (kTrackBase[i] == track) return i;
    return -1;
}

static void emit(World *w, const Entity *e, s32 id, u32 vol, u32 pan, u32 track, s32 pitch, u32 flags, u32 extra,
                 u32 extra2)
{
    u32 a[8] = { (u32)id, vol, pan, track, (u32)pitch, flags, extra, extra2 };
    sim_emit(w, e, MELEE_EV_SFX, a, 8);
}

// ref: ft_0877.c:ft_80087D0C. Its remaps are for states the engine doesn't have: the giant, tiny
// and metal voices (ft_80087C70, x2228_b3 / x2220_b5-6 / is_metal), Nana's alternate ids and the
// Kirby-copy bank swap (lbAudioAx_800233EC under fn_80026E58(0x21)). With none of them the id is
// unchanged.
static s32 remap(const Entity *e, s32 id)
{
    (void)e;
    return id;
}

// ref: ft_0877.c:ft_PlaySFX: track 0; ids 332-370 (the footstep-like shared sounds) get a pitch
// roll of HSD_Randi(200) - 100 cents, which we draw from the cosmetic stream.
static void play(World *w, Entity *e, s32 id, u32 vol, u32 pan, u32 flags)
{
    id = remap(e, id);
    s32 pitch = 0;
    if (id >= 332 && id <= 370) pitch = (s32)rng_cosmetic(w, 200) - 100;
    if (id >= MELEE_SFX_NONE) return;   // lbAudioAx_800237A8: 0x83D60 plays nothing
    emit(w, e, id, vol, pan, 0, pitch, flags, 0, 0);
}

void melee_sfx_play(World *w, Entity *e, s32 id, u32 vol, u32 pan) { play(w, e, id, vol, pan, 0); }

void melee_sfx_stage(World *w, s32 id)
{
    u32 a[8] = { (u32)id, 0x7F, 0x40, 0, 0, 0, 0, 0 };
    sim_emit_game(w, SM_GAME_MELEE, MELEE_EV_SFX, a, 8);
}

// ref: ft_0881.c: ft_800881D8 (0x1E, the voice: keys 0x1E and 0x2A off first), ft_80088328 (0x2A:
// the same two), ft_80088478 (0x36), ft_80088510 (0x42), ft_800885A8 (0x4E), ft_80088640 (0x5A),
// ftCo_800886D8 (0x72). MELEE_SFX_KEYOFF keys the track off instead; MELEE_SFX_NONE does nothing.
static void play_track(World *w, Entity *e, s32 id, u32 vol, u32 pan, MeleeSfxTrack base, u32 extra_flags);

void melee_sfx_play_track(World *w, Entity *e, s32 id, u32 vol, u32 pan, MeleeSfxTrack base)
{
    play_track(w, e, id, vol, pan, base, 0);
}

static void play_track(World *w, Entity *e, s32 id, u32 vol, u32 pan, MeleeSfxTrack base, u32 extra_flags)
{
    if (id == MELEE_SFX_NONE) return;
    s32 bit = melee_sfx_track_bit(base);
    bool voice_pair = base == MSFX_TR_VOICE || base == MSFX_TR_2A;
    if (id == MELEE_SFX_KEYOFF) {
        // ft_800881D8 with 0x83D61 keys only 0x1E off, ft_80088328 only 0x2A
        melee_sfx_stop(w, e, 1u << bit, 0);
        return;
    }
    id = remap(e, id);
    u32 flags = MSFX_F_OWNER | (base == MSFX_TR_VOICE ? MSFX_F_VOICE : 0) | extra_flags;
    // the voice pair: ft_80088770 + ft_800887CC key both tracks off before the new sound
    u32 cut = voice_pair ? (1u << melee_sfx_track_bit(MSFX_TR_VOICE)) | (1u << melee_sfx_track_bit(MSFX_TR_2A)) : 0;
    if (cut) melee_sfx_stop(w, e, cut, 0);
    emit(w, e, id, vol, pan, base, 0, flags, 0, 0);
}

// ref: ft_0881.c:ft_800889F4: sfx->sfx_ids[HSD_Randi(sfx->num)] on the voice track. The pick is
// drawn from the cosmetic stream.
void melee_sfx_play_random(World *w, Entity *e, DataAddr arr)
{
    if (!arr) return;
    const DataArena *a = world_data(w, SM_GAME_MELEE);
    const u8 *p = data_ptr(a, arr);
    s32 n = be_s32(p);
    DataAddr ids = be_u32(p + 4);
    if (n <= 0 || !ids) return;
    u32 k = rng_cosmetic(w, (u32)n);
    play_track(w, e, be_s32(data_ptr(a, ids + 4 * k)), 0x7F, 0x40, MSFX_TR_VOICE, MSFX_F_RANDOM);
}

void melee_sfx_stop(World *w, Entity *e, u32 mask, u32 flags)
{
    u32 a[2] = { mask, flags };
    sim_emit(w, e, MELEE_EV_SFX_STOP, a, 2);
}

// ref: fighter.c:Fighter_ChangeMotionState: without Ft_MF_KeepSfx (1 << 9), ft_80088884,
// ft_800888E0 and ft_800887CC key the 0x42, 0x4E and 0x2A tracks off, before the new motion's
// script runs its first frame.
void melee_sfx_motion_change(World *w, Entity *e, u32 mflags)
{
    if (mflags & (1u << 9)) return;
    melee_sfx_stop(w, e,
                   (1u << melee_sfx_track_bit(MSFX_TR_42)) | (1u << melee_sfx_track_bit(MSFX_TR_4E)) |
                       (1u << melee_sfx_track_bit(MSFX_TR_2A)),
                   0);
}

// FtSFX (ftData.x4C, ft/types.h): smash (FtSFXArr *) at 0, ids at 4..0x18 and 0x24..0x34, FtSFXArr *
// at 0x1C and 0x20.
static const u8 *ft_sfx(const World *w, const Entity *e)
{
    DataAddr s = e->kind == SM_KIND_FIGHTER ? melee_char(w, e)->sfx : 0;
    return s ? data_ptr(world_data(w, SM_GAME_MELEE), s) : NULL;
}

s32 melee_sfx_field(const World *w, const Entity *e, u32 off)
{
    const u8 *s = ft_sfx(w, e);
    return s ? be_s32(s + off) : MELEE_SFX_NONE;
}

DataAddr melee_sfx_array(const World *w, const Entity *e, u32 off)
{
    const u8 *s = ft_sfx(w, e);
    return s ? be_u32(s + off) : 0;
}

// ref: ftaction.c:ftAction_80071B50 (0x11): behaviours 0-6 play through one of the wrappers, 10-15
// key a track off.
static void sfx_cmd(World *w, Entity *e, u32 behavior, s32 id, u32 vol, u32 pan, u32 flags)
{
    static const u8 kPlay[7] = { 0, MSFX_TR_SWING, MSFX_TR_VOICE, MSFX_TR_42, MSFX_TR_4E, MSFX_TR_5A, MSFX_TR_2A };
    static const u8 kOff[6] = { MSFX_TR_SWING, MSFX_TR_VOICE, MSFX_TR_42, MSFX_TR_4E, MSFX_TR_5A, MSFX_TR_2A };
    if (behavior == 0) play(w, e, id, vol, pan, flags);
    else if (behavior <= 6) play_track(w, e, id, vol, pan, (MeleeSfxTrack)kPlay[behavior], flags);
    else if (behavior >= 10 && behavior <= 15) melee_sfx_stop(w, e, 1u << melee_sfx_track_bit(kOff[behavior - 10]), 0);
}

// The raw words of a command as big-endian bytes, for the generated field accessors.
static void words_be(const u32 *args, u32 n, u8 *out)
{
    for (u32 i = 0; i < n; i++) {
        out[4 * i] = (u8)(args[i] >> 24);
        out[4 * i + 1] = (u8)(args[i] >> 16);
        out[4 * i + 2] = (u8)(args[i] >> 8);
        out[4 * i + 3] = (u8)args[i];
    }
}

bool melee_sfx_script_op(World *w, Entity *e, u32 op, const u32 *args, u32 nargs)
{
    u8 b[8 * 4];
    if (nargs > 8) nargs = 8;
    words_be(args, nargs, b);
    switch (op) {
    case 0x11: {   // ref: ftAction_80071B50
        if (nargs < 3) return true;
        u32 beh = sound_effect_0_behavior(b);
        sfx_cmd(w, e, beh, (s32)args[1], sound_effect_2_volume(b + 8), sound_effect_2_panning(b + 8), 0);
        return true;
    }
    case 0x12:     // ref: ftAction_80071CCC: a random smash voice (FtSFX.smash)
        melee_sfx_play_random(w, e, melee_sfx_array(w, e, 0x0));
        return true;
    case 0x26: {   // ref: ftAction_80071FC8: one of up to six ids, HSD_Randi(random_range)
        if (nargs < 7) return true;
        u32 range = pseudo_random_sfx_0_random_range(b);
        if (range == 0) return true;   // HSD_Randi(0): the game's own pick is undefined; play nothing
        u32 k = rng_cosmetic(w, range);
        if (k > 5) return true;
        sfx_cmd(w, e, pseudo_random_sfx_0_behavior(b), (s32)args[1 + k], pseudo_random_sfx_0_volume(b),
                pseudo_random_sfx_0_panning(b), range > 1 ? MSFX_F_RANDOM : 0);
        return true;
    }
    case 0x27: {   // ref: ftAction_80072320: a sound object (lbAudioAx_800263E8)
        if (nargs < 4) return true;
        u32 mode = stage_sfx_0_sfx_base(b), which = stage_sfx_0_x2_b0_7(b), pitch = stage_sfx_0_pitch_select(b);
        s32 id = remap(e, (s32)args[1]);
        if (id >= MELEE_SFX_NONE) return true;
        // direction 0.0 (pitch_select 0): fn_80025FAC draws the sweep's direction, HSD_Randi(2)
        s32 dir = pitch == 1 ? 1 : pitch == 2 ? -1 : pitch == 3 ? (e->posture.facing < 0 ? -1 : 1) : 0;
        if (dir == 0) dir = rng_cosmetic(w, 2) == 0 ? 1 : -1;
        static const u8 kWhich[7] = { 0, MSFX_TR_SWING, MSFX_TR_VOICE, MSFX_TR_42, MSFX_TR_4E, MSFX_TR_5A, MSFX_TR_2A };
        u32 track = which < 7 ? kWhich[which] : 0;
        u32 end_frame = stage_sfx_2_x2_b0_15(b + 8);
        u32 pl = stage_sfx_3_x2_b0_7(b + 12), pr = stage_sfx_3_x3_b0_7(b + 12);
        u32 flags = MSFX_F_POSITIONAL | (track ? MSFX_F_OWNER : 0) | (track == MSFX_TR_VOICE ? MSFX_F_VOICE : 0);
        emit(w, e, id, 127, 64, track, 0, flags, (mode << 24) | (pl << 16) | (pr << 8) | (dir > 0 ? 1u : 0u), end_frame);
        return true;
    }
    case 0x36:     // ref: ftAction_80072CD8 (footstep): the floor's material may change the id
    case 0x37: {   // ref: ftAction_80072E4C (landing): plus 0x46, and a material effect
        if (nargs < 3 || e->situation != SM_GROUND) {
            // no floor: the footstep plays its own sound, the landing its 0x46 and its own
            if (nargs >= 3) {
                if (op == 0x37) melee_sfx_play(w, e, 0x46, 0x7F, 0x40);
                if (op == 0x36 || !(unk_fx_0_x1_b0_7(b) & 1))
                    sfx_cmd(w, e, sound_effect_0_behavior(b), (s32)args[1], sound_effect_2_volume(b + 8),
                            sound_effect_2_panning(b + 8), 0);
            }
            return true;
        }
        // The id is a stage table's (mpLib_803BF248[grkind][material]): the presentation resolves
        // it (melee_audio.c) from the event. `cmd_flag` (landing's x1_b0_7 & 1) skips its own sound.
        u32 kind = op == 0x36 ? 0 : 1, cmd_flag = op == 0x37 ? (unk_fx_0_x1_b0_7(b) & 1) : 0;
        u32 beh = sound_effect_0_behavior(b);
        emit(w, e, remap(e, (s32)args[1]), sound_effect_2_volume(b + 8), sound_effect_2_panning(b + 8), beh, 0,
             MSFX_F_STEP, (kind << 8) | (cmd_flag << 10) | (e->coll.floor_material & 0xFF), 0);
        return true;
    }
    default:
        return false;
    }
}

// ref: it/itanimlist.c:it_8027978C (item op 0x10): sub-op 0 Item_8026AE84 (no slot), 1
// Item_8026AF0C (slot 1, which keys its last sound off), 2 Item_8026AFA0 (slot 2); 10 and 11 key
// slot 1 / slot 2 off. The item's words: [0] sub-op in bits 18..25, [1] id, [2] vol and pan bytes.
bool melee_sfx_item_op(World *w, Entity *it, u32 op, const u32 *args, u32 nargs)
{
    if (op != 0x10 || nargs < 1) return false;
    u32 sub = (args[0] >> 18) & 0xFF;
    if (sub <= 2 && nargs >= 3) {
        s32 id = (s32)args[1];
        u32 vol = (args[2] >> 8) & 0xFF, pan = args[2] & 0xFF;
        if (id == 540000) return true;               // Item_8026AE84: none
        if (id == 540001) {                          // key the slot off
            if (sub) melee_sfx_stop(w, it, 1u << (7 + sub), 0);
            else emit(w, it, 540000, vol, pan, 0, 0, 0, 0, 0);
            return true;
        }
        if (id >= MELEE_SFX_NONE) return true;
        emit(w, it, id, vol, pan, sub ? 0xF0 + sub : 0, 0, sub ? MSFX_F_OWNER : 0, 0, 0);
        return true;
    }
    if (sub == 10 || sub == 11) melee_sfx_stop(w, it, 1u << (sub - 10 + 8), 0);
    return true;
}

// ref: item.c:Item_8026AE84 (no slot; vol and pan as its callers pass 0x7F / 0x40): an item's own sound, e.g. the
// pick-up sound (it_2725.c:it_80273168: ItemAttr.x6C) and the drop sound (it_802731A4: x74).
void melee_sfx_item_play(World *w, Entity *it, s32 id, u32 vol, u32 pan)
{
    if (id >= MELEE_SFX_NONE) return;   // 540000 none; 540001 plays 540000 (nothing)
    emit(w, it, id, vol, pan, 0, 0, 0, 0, 0);
}

// ref: ftcoll.c:ftColl_80078C70 after ftColl_80076ED8: an intangible or invincible target plays
// ftColl_803C0C40[severity] (141-143) through ft_PlaySFX; else lbColl_80005BB0 plays
// lbColl_803B9880[kind * 3 + severity] through lbAudioAx_80024184, which puts the common hit
// sounds on their own shared tracks (7-0x18), so each cuts its own last one.
bool melee_sfx_hit(World *w, Entity *victim, u32 sfx_kind, u32 sfx_severity, bool invincible)
{
    static const s32 kTink[3] = { 141, 142, 143 };
    // ref: lbcollision.c:lbColl_803B9880 (14 kinds x 3 severities)
    static const s32 kHit[14 * 3] = {
        0x83D60, 0x83D60, 0x83D60, 0x5B, 0x5A, 0x59, 0x58, 0x57, 0x56, 0x6F, 0x70, 0x71,
        0x54, 0x54, 0x54, 0x5A, 0x59, 0xDF, 0xE1, 0xE1, 0xE1, 0x62, 0x63, 0x64,
        0x65, 0x66, 0x67, 0x4461B, 0x4461B, 0x4461B, 0xF1, 0xF1, 0xF1, 0x5E, 0x5D, 0x5C,
        0x35BAF, 0x35BB2, 0x35BB5, 0x83D60, 0x83D60, 0x20D,
    };
    if (invincible) {
        if (sfx_severity < 3) melee_sfx_play(w, victim, kTink[sfx_severity], 0x7F, 0x40);
        return sfx_severity < 3;
    }
    u32 k = sfx_kind * 3 + sfx_severity;
    if (k >= SM_ARRAY_COUNT(kHit)) return false;
    s32 id = kHit[k];
    if (id >= MELEE_SFX_NONE) return false;
    // ref: lbaudio_ax.c:lbAudioAx_80024184: the shared track by id (0x20D keeps the caller's:
    // kind 13 severity 2, whose caller gives the owner's 0x72 track)
    u32 track = 0, flags = 0;
    switch (id) {
    case 0x56: track = 9; break;   case 0x57: track = 8; break;   case 0x58: track = 7; break;
    case 0x59: track = 0xC; break; case 0x5A: track = 0xB; break; case 0x5B: track = 0xA; break;
    case 0x6F: track = 0xD; break; case 0x70: track = 0xE; break; case 0x71: track = 0xF; break;
    case 0x65: track = 0x10; break; case 0x66: track = 0x11; break; case 0x67: track = 0x12; break;
    case 0x54: track = 0x17; break; case 0x12E: track = 0x18; break;
    case 0x20D: track = MSFX_TR_72; flags = MSFX_F_OWNER; break;
    default: break;
    }
    if (track && !flags) flags = MSFX_F_SHARED;
    emit(w, victim, id, 0x7F, 0x40, track, 0, flags | MSFX_F_HIT, 0, 0);
    return true;
}

// ref: ftcoll.c:ftColl_800784B4: two slashing hitboxes play one of 107-109 (HSD_Randi(3), drawn
// from the cosmetic stream), anything else 0x6A.
void melee_sfx_clank(World *w, Entity *e, bool both_slash)
{
    if (both_slash) play(w, e, 107 + (s32)rng_cosmetic(w, 3), 0x7F, 0x40, MSFX_F_RANDOM);
    else melee_sfx_play(w, e, 0x6A, 0x7F, 0x40);
}

// ref: ftCo_Damage.c:ftCo_8008DCE0: a launch strong enough plays a sound and a random voice when
// hitlag ends: kb * x154 >= x20C: 0x4F and FtSFX.x20; >= x208: 0x50 and FtSFX.x1C. Not after a
// launch off the floor (var_r27).
void melee_sfx_damage_set(World *w, Entity *e, f32 scaled_kb, bool may_voice)
{
    MeleeExt *x = melee_ext(e);
    x->sfx_damage = 0;
    if (!may_voice) return;
    if (scaled_kb >= CD(w, x20C)) x->sfx_damage = 2;
    else if (scaled_kb >= CD(w, x208)) x->sfx_damage = 1;
}

// ref: ftCo_DamageFall.c:ftCo_80090718
void melee_sfx_damage_play(World *w, Entity *e)
{
    MeleeExt *x = melee_ext(e);
    if (!x->sfx_damage) return;
    u8 tier = x->sfx_damage;
    x->sfx_damage = 0;
    melee_sfx_play(w, e, tier == 2 ? 0x4F : 0x50, 0x7F, 0x40);
    melee_sfx_play_random(w, e, melee_sfx_array(w, e, tier == 2 ? 0x20 : 0x1C));
}

// ref: ftCo_DownBound.c:ftCo_800976A4 / ftCo_80097630: the speed (|self + knockback velocity| x
// weight) against x1F0 and x1F4 picks one of four; the ids are the floor material's (its x3C row)
// and, when its flag says so, the common ones (ftCo_DownBound_SfxIds 9-12): the presentation
// resolves them (melee_audio_step_ids).
void melee_sfx_bound(World *w, Entity *e)
{
    f32 vx = e->kin.ch[KIN_SELF].x + e->kin.ch[KIN_KNOCKBACK].x, vy = e->kin.ch[KIN_SELF].y + e->kin.ch[KIN_KNOCKBACK].y;
    f32 d = sm_sqrtf(vx * vx + vy * vy) * ATTR(w, e, weight);
    u32 tier = d >= CD(w, x1F0) ? 0 : d >= CD(w, x1F4) ? 1 : 3;   // the second x1F4 test never picks 2
    u32 mat = e->situation == SM_GROUND ? (e->coll.floor_material & 0xFF) : 0xFF;
    emit(w, e, 9, 0x7F, 0x40, 0, 0, MSFX_F_STEP, (2u << 8) | mat, tier);
}

// ref: gr/ground.c:Ground_801C24F8 (VS mode, arg1 = 4): HSD_Randi(12) or HSD_Randi(RANDI_MAX)
// against StageParam.x16 picks the stage's alternate song. The roll is the cosmetic stream's;
// the presentation applies the stage's own rule to it.
void melee_sfx_bgm(World *w, Entity *e, u32 stkind)
{
    u32 a[2] = { rng_cosmetic(w, 0), stkind };
    sim_emit(w, e, MELEE_EV_BGM, a, 2);   // an entity's event: it names the game (SimEvent.game)
}

void melee_sfx_bgm_stage(World *w)
{
    const Entity *e0 = w->nentities > 0 ? &w->entities[0] : NULL;
    if (e0 && e0->game == SM_GAME_MELEE && (e0->kind == SM_KIND_FIGHTER || e0->kind == SM_KIND_DORMANT)) return;   // (melee_spawn_fighter's)
    u32 a[2] = { rng_cosmetic(w, 0), 0 };
    sim_emit_game(w, SM_GAME_MELEE, MELEE_EV_BGM, a, 2);
}
