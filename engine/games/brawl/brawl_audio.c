// brawl_audio.c — Brawl's sound, presentation side (see brawl_audio.h). Not sim code: it runs on the
// frontend's thread between frames (the fx queue's hooks) and inside the mixer's music pull, and never
// touches a World.
//
// What it plays:
//   - the sim's structured sound events (brawl_sound.h: BRAWL_EV_SFX, _SFX_STOP, _VOICE, _HIT_SFX) and
//     the raw PSA sound events of the threads the gameplay runtime runs (0A xx, the voice clips);
//   - each sound as the brsar says (brawl_audio_rsar.h): its RWSD wave (Wii DSP ADPCM, decoded on first
//     play and kept), the sound's volume, the RWSD's pan and pitch, the note's release at a stop; on the
//     voice bus for the fighters' voices (snd_vc_*), the effects bus for the rest;
//   - NW4R's per-player caps (snd_player_chara 16, versus_common 16, ...): a new sound past the cap
//     takes the place of the lowest-priority one of its player unless that one outranks it (ogws
//     SoundPlayer::CheckPlayableSoundCount);
//   - 3D pan: a sound that takes the 3D pan (its Sound3DParam doesn't opt out, flags bit 1) follows its
//     owner across the screen, +-0.9 at the edges (ogws Sound3DManager: mPanRange 0.9), through the
//     mixer's positional pan;
//   - the stage music: the stage's My Music list's main song (snd_bgm.dat; claim
//     brawl.sound.stage-music) streamed from its BRSTM, looping;
//   - the narrator through the game's aux effects, live (claims brawl.audio.aux-*): a sound sends to the Wii's aux
//     buses A, B and C at its RWSD's fx sends (/127), and to A also at the stage's effect volume while the stage
//     is up (sndSystem::playSE / startSE: BasicSound::SetFxSend(AUX_A, effect volume)). sndSystem runs a ReverbHi
//     on B (1.5 s) and a Delay on C (200 ms) from boot; the stage's STPM appends its own reverb and/or delay to A
//     (Stage::setSoundParameters), cleared with the stage (the results screen hears B and C only). The narrator's
//     sounds send 0 / 49 / 23. Only the narrator's calls take them yet (divergence brawl.audio.aux-sfx).
// Data comes through the import cache (<root>/brawl/sound/): the archive's header, symbols and info
// ("rsar/meta"), each sound group's files and wave data as the archive has them ("rsar/group/<n>"), each
// fighter's Misc Sound Lists ("lists/<fighter>"). The ADPCM is decoded here when a sound first plays.
#include "brawl_audio.h"
#include "brawl_stage.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "au_dsp.h"
#include "brawl_arc.h"
#include "brawl_audio_rsar.h"
#include "brawl_disc.h"
#include "brawl_fighter.h"
#include "brawl_fighters.h"
#include "brawl_game.h"
#include "brawl_sound.h"
#include "sm_cache.h"
#include "sm_lock.h"
#include "au_label.h"
#include "brawl_damage.h"

// --- the sounds' labels (au_label.h) ------------------------------------------------------------------------------------------
// The statuses (the Fighter.pac action ids: brawl_game.h's BST_*) as shared groups: Smash 4's numbering one lower from the guard
// to the air attack (S4ST_ATTACK 0x25 is BST_ATTACK 0x24, the smashes' start, hold and swing 0x2A..0x32), the specials from 0x112
// (brawl_hit.c: "a special under way"). The taunts and the Final Smash aren't told apart (their sounds' names say "final").
static u8 brawl_label_group(s32 st)
{
    if (st >= 0x112) return AU_GRP_SPECIAL;
    switch (st) {
    case BST_DEAD: return AU_GRP_DEAD;
    case BST_ENTRY: return AU_GRP_ENTRY;
    case 0x2B: case 0x2E: case 0x31: return AU_GRP_CHARGE;   // AttackS4Hold, AttackLw4Hold, AttackHi4Hold
    case 0x2A: case BST_ATTACK_S4: case 0x2D: case 0x2F: case 0x30: case 0x32: return AU_GRP_SMASH;
    case BST_GUARD_DAMAGE: return AU_GRP_GUARD_HIT;
    case 0x76: return AU_GRP_ATTACK;   // CliffAttack (brawl_cliff.h)
    default: break;
    }
    if (st >= 0x1 && st <= 0x9) return AU_GRP_MOVE;
    if (st >= BST_JUMP_SQUAT && st <= 0x0D) return AU_GRP_JUMP;
    if (st >= BST_LANDING && st <= BST_LANDING_FALL_SPECIAL) return AU_GRP_LAND;
    if (st >= BST_GUARD_ON && st <= BST_GUARD_OFF) return AU_GRP_GUARD;
    if (st >= BST_ESCAPE && st <= BST_ESCAPE_AIR) return AU_GRP_DODGE;
    if (st >= BST_ATTACK && st <= BST_ATTACK_AIR) return AU_GRP_ATTACK;
    if (st >= BST_CATCH && st < BST_CAPTURE_PULLED) return AU_GRP_THROW;
    if (st >= BST_CAPTURE_PULLED && st < BST_SHIELD_BREAK_FLY) return AU_GRP_DAMAGE;
    if (st >= BST_SHIELD_BREAK_FLY && st <= BST_FURAFURA) return AU_GRP_SHIELD_BREAK;
    if (st >= 0x73 && st <= 0x7B) return AU_GRP_LEDGE;   // CliffCatchMove .. CliffJump3 (brawl_cliff.c)
    return AU_GRP_NONE;
}

// The hit sound's type (hit_table below: 1 punch, 2 kick, 3 sword, 7 electric, 8 fire, 9 water, 11 bomb, 16 magic, ...)
static u8 brawl_label_hit_element(s32 t)
{
    switch (t) {
    case 3: case 14: return AU_EL_SLASH;
    case 7: return AU_EL_ELECTRIC;
    case 8: return AU_EL_FIRE;
    case 9: return AU_EL_WATER;
    case 11: return AU_EL_EXPLOSIVE;
    case 16: case 22: return AU_EL_MAGIC;
    default: return t > 0 ? AU_EL_PHYSICAL : AU_EL_NONE;
    }
}

// A hitbox's element (brawl_damage.h's BRAWL_ELEMENT_*: 2 slash, 3 electric, 4 ice, 5 fire, 14 flower, 17 grass, 18 water, 19 darkness,
// 21 aura)
static u8 brawl_label_element(u32 el, u32 sound, u32 game)
{
    (void)sound, (void)game;
    switch (el) {
    case 2: return AU_EL_SLASH;
    case BRAWL_ELEMENT_ELEC: return AU_EL_ELECTRIC;
    case BRAWL_ELEMENT_ICE: return AU_EL_ICE;
    case 5: return AU_EL_FIRE;
    case BRAWL_ELEMENT_FLOWER: case 17: return AU_EL_GRASS;
    case 18: return AU_EL_WATER;
    case 19: case BRAWL_ELEMENT_AURA: return AU_EL_MAGIC;
    default: return AU_EL_PHYSICAL;
    }
}

static const AuLabelMap kBrawlLabels = { "brawl", SM_GAME_BRAWL, brawl_label_group, brawl_label_element, brawl_label_hit_element, -16.1F };

#define MAX_INST 96
#define MAX_STOPS 64
#define MAX_KIND 0x40
#define BRSAR_PATH "sound/smashbros_sound.brsar"
#define CACHE_VERSION 2   // (2: Nana's own voice lists)
// Our mix level: NW4R's volumes are linear amplitudes up to full scale; this keeps a smash, its voice and
// its hit over the stage music under the mixer's limiter (-3 dB; not the game's, whose final mix wasn't
// measured: divergence brawl.audio.mix-level)
#define MIX_GAIN 0.7F

typedef struct Snd {       // a wave sound, decoded
    AuPcm pcm;
    s16 *data;
    BrsarSound info;
    f32 vol, pan, pitch;
    u32 release;           // key-off frames
    u8 voice;              // a fighter's voice (snd_vc_*)
    u8 fx_send[3];         // the RWSD's aux A/B/C sends, 0..127
} Snd;

typedef struct Group {     // a sound group's files and wave data
    u8 *blob;              // [u32 size][u32 wave size][files][wave data]
    u32 size, wsize;
    u8 state;              // 0 not tried, 1 loaded, 2 absent
} Group;

typedef struct Lists {     // a fighter's Misc Sound Lists
    u8 state;
    u32 n;
    u32 start[17];         // list k's ids: ids[start[k] .. start[k + 1])
    u32 *ids;
} Lists;

typedef struct Inst {      // a sound playing
    u8 active, ducked, transient, loop, bus, prio;
    u32 id, player;
    s32 owner, status;
    u32 voice;             // mixer handle
    u32 release;
    u64 key_tick;          // the event's fx key (a stop only reaches older sounds)
    u32 key_seq;
    u32 cause;             // the fx instance that started it
} Inst;

typedef struct Stop {      // a stop event and the sounds it holds ducked
    u8 active;
    u32 cause;
    u16 n;
    u16 inst[MAX_INST];
} Stop;

struct BrawlAudio {
    AuMixer *mix;
    AuCause cause;             // the sound being started (au_label.h): set by spawn before play()
    s32 call[SM_CALL_COUNT];   // the narrator's sound for each SmCall (a Brawl stage's), -1 none
    Brsar rsar;
    Group *grp;
    Snd **snd;
    u8 *snd_state;         // 0 not tried, 1 ok, 2 absent
    Lists lists[MAX_KIND];
    s8 ent_kind[AU_MAX_ENTITIES];      // each entity's ftKind as its events said, -1 unknown
    s32 ent_status[AU_MAX_ENTITIES];   // its status as its last event said
    s32 hit_se[32][4];                 // [hitbox sound type][level] -> sound id, -1 none
    Inst inst[MAX_INST];
    Stop stop[MAX_STOPS];
    u32 next_cause;
    bool in_create;                    // the archive read for the cache's builds is kept until create ends
    // music
    u8 *strm;
    BrstmStream bs;
    s32 song;
    bool music_mine;
    f32 music_vol;
    char song_stem[64];                // the playing stream's BRSTM stem ("X04": the inventory's track id)
    u32 strm_size;
    // the aux buses (the mixer's; 0 none): A the stage's effect, B the boot ReverbHi, C the boot Delay
    u8 aux[3];
    f32 effect_vol;                    // the stage's AUX A send for every sound (STPM; 0 no stage effect)
};

// --- data through the import cache -------------------------------------------------------------------

// The whole archive, read once while a build needs it (106.8 MB; freed after the builds of a create).
static u8 *s_brsar;
static u32 s_brsar_size;

static const u8 *brsar_bytes(u32 *size)
{
    if (!s_brsar) {
        const BrawlFs *fs = brawl_fs();
        if (!fs) return NULL;
        sm_lock(SM_GAME_BRAWL);   // the disc handle is the importers' too (sm_lock.h)
        s_brsar = brawl_fs_read(fs, BRSAR_PATH, &s_brsar_size);
        sm_unlock(SM_GAME_BRAWL);
    }
    *size = s_brsar_size;
    return s_brsar;
}

static void brsar_bytes_free(void)
{
    free(s_brsar);
    s_brsar = NULL;
    s_brsar_size = 0;
}

static bool build_meta(void *user, SmWriter *out, char *err, size_t errlen)
{
    (void)user;
    u32 size;
    const u8 *b = brsar_bytes(&size);
    u32 n = b ? brsar_meta_size(b, size) : 0;
    if (!n || n > size) {
        snprintf(err, errlen, "%s not on the disc", BRSAR_PATH);
        return false;
    }
    sm_put_bytes(out, b, n);
    return true;
}

typedef struct GroupBuild { const Brsar *r; u32 g; } GroupBuild;

static bool build_group(void *user, SmWriter *out, char *err, size_t errlen)
{
    const GroupBuild *gb = user;
    u32 off, sz, woff, wsz, n, size;
    if (!brsar_group(gb->r, gb->g, &off, &sz, &woff, &wsz, &n)) {
        snprintf(err, errlen, "no group %u", gb->g);
        return false;
    }
    const u8 *b = brsar_bytes(&size);
    if (!b || (u64)off + sz > size || (u64)woff + wsz > size) {
        snprintf(err, errlen, "group %u outside the archive", gb->g);
        return false;
    }
    sm_put_u32(out, sz);
    sm_put_u32(out, wsz);
    sm_put_bytes(out, b + off, sz);
    sm_put_bytes(out, b + woff, wsz);
    return true;
}

static bool cache_load(const char *item, SmCacheBuildFn fn, void *user, u8 **bytes, size_t *len)
{
    SmCacheKey k = { "brawl", "sound", item, brawl_source(), CACHE_VERSION };
    char err[160];
    bool ok = sm_cache_get_or_build(&k, fn, user, bytes, len, NULL, err, sizeof err);
    if (!ok) fprintf(stderr, "brawl audio: %s: %s\n", item, err);
    return ok;
}

static Group *group_load(BrawlAudio *ba, u32 g)
{
    if (g >= ba->rsar.ngroups) return NULL;
    Group *gr = &ba->grp[g];
    if (gr->state) return gr->state == 1 ? gr : NULL;
    char item[48];
    snprintf(item, sizeof item, "rsar/group/%u", g);
    GroupBuild gb = { &ba->rsar, g };
    u8 *b = NULL;
    size_t n = 0;
    bool ok = cache_load(item, build_group, &gb, &b, &n);
    if (!ba->in_create) brsar_bytes_free();       // a lazy load mid-match doesn't keep the archive
    if (!ok || n < 8) {
        free(b);
        gr->state = 2;
        return NULL;
    }
    SmReader rd = { b, n, 0, false };
    gr->size = sm_get_u32(&rd);
    gr->wsize = sm_get_u32(&rd);
    if ((u64)8 + gr->size + gr->wsize > n) {
        free(b);
        gr->state = 2;
        return NULL;
    }
    gr->blob = b;
    gr->state = 1;
    return gr;
}

// A fighter's Misc Sound Lists (misc section + 0x2C: {offset, count} of {offset, count} of u32 sound
// ids; BrawlCrate DataMiscNode.cs MoveDefSoundDatasNode, brawllib_rs misc_section.rs), as
// [u32 lists][u32 count, ids...]... in the cache.
static bool build_lists(void *user, SmWriter *out, char *err, size_t errlen)
{
    const BrawlFighterFiles *ff = user;
    const BrawlFs *fs = brawl_fs();
    char path[128];
    snprintf(path, sizeof path, "fighter/%s/Fit%s.pac", ff->dir, ff->pac);
    u32 size = 0;
    sm_lock(SM_GAME_BRAWL);
    u8 *pac = fs ? brawl_fs_read(fs, path, &size) : NULL;
    sm_unlock(SM_GAME_BRAWL);
    if (!pac) {
        snprintf(err, errlen, "%s not on the disc", path);
        return false;
    }
    DataArena a;
    data_arena_init(&a, size * 4u + (8u << 20));
    BrawlFighterData f;
    bool ok = brawl_fighter_load(&a, pac, size, &f);
    free(pac);
    if (!ok) {
        data_arena_free(&a);
        snprintf(err, errlen, "%s: not a moveset", path);
        return false;
    }
    DataAddr misc = f.hdr[BRAWL_FTDATA_MISC / 4];
    DataAddr sd = misc && brawl_moveset_contains(&f.ms, misc + 0x2C, 4) ? be_u32(data_ptr(&a, misc + 0x2C)) : 0;
    u32 nl = 0;
    DataAddr tab = 0;
    if (sd && brawl_moveset_contains(&f.ms, sd, 8)) {
        tab = be_u32(data_ptr(&a, sd));
        nl = be_u32(data_ptr(&a, sd + 4));
    }
    // Nana's Misc Sound Lists are her own: FitPopo.pac's data header words 41 / 42 (the table and its count, after her subaction tables at 31..34);
    // her list 3 starts with 1678, the KO voice the probe heard (sp_popo_s_edge tick 361). Claim brawl.nana.voice-lists.
    if (ff->kind == 0x10 && brawl_moveset_contains(&f.ms, f.data, 4 * 43)) {
        DataAddr nt = be_u32(data_ptr(&a, f.data + 4 * 41));
        u32 nn = be_u32(data_ptr(&a, f.data + 4 * 42));
        if (nn > 0 && nn <= 16 && brawl_moveset_contains(&f.ms, nt, 8 * nn)) tab = nt, nl = nn;
    }
    if (nl > 16) nl = 16;
    sm_put_u32(out, nl);
    for (u32 i = 0; i < nl; i++) {
        u32 n = 0;
        DataAddr ids = 0;
        if (brawl_moveset_contains(&f.ms, tab + 8 * i, 8)) {
            ids = be_u32(data_ptr(&a, tab + 8 * i));
            n = be_u32(data_ptr(&a, tab + 8 * i + 4));
        }
        if (n > 64 || !brawl_moveset_contains(&f.ms, ids, 4 * n)) n = 0;
        sm_put_u32(out, n);
        for (u32 j = 0; j < n; j++) sm_put_u32(out, be_u32(data_ptr(&a, ids + 4 * j)));
    }
    brawl_fighter_free(&f);
    data_arena_free(&a);
    return true;
}

static const BrawlFighterFiles *fighter_files(s32 kind)
{
    for (int i = 0; i < BRAWL_NFIGHTERS; i++)
        if (kBrawlFighters[i].kind == kind) return &kBrawlFighters[i];
    return NULL;
}

static Lists *lists_load(BrawlAudio *ba, s32 kind)
{
    if (kind < 0 || kind >= MAX_KIND) return NULL;
    Lists *l = &ba->lists[kind];
    if (l->state) return l->state == 1 ? l : NULL;
    const BrawlFighterFiles *ff = fighter_files(kind);
    if (!ff) {
        l->state = 2;
        return NULL;
    }
    char item[48];
    snprintf(item, sizeof item, "lists/%s", ff->name);
    u8 *b = NULL;
    size_t n = 0;
    bool ok = cache_load(item, build_lists, (void *)ff, &b, &n);
    if (!ok) {
        l->state = 2;
        return NULL;
    }
    SmReader rd = { b, n, 0, false };
    u32 nl = sm_get_u32(&rd);
    if (nl > 16) nl = 0;
    l->ids = calloc(n / 4 + 1, sizeof *l->ids);
    u32 k = 0;
    for (u32 i = 0; i < nl && !rd.bad; i++) {
        l->start[i] = k;
        u32 m = sm_get_u32(&rd);
        for (u32 j = 0; j < m && !rd.bad && k < n / 4; j++) l->ids[k++] = sm_get_u32(&rd);
    }
    l->start[nl] = k;
    l->n = rd.bad ? 0 : nl;
    free(b);
    l->state = 1;
    return l;
}

// --- sounds ---------------------------------------------------------------------------------------------

static void fill_pcm(Snd *s, BrsarWave *w)
{
    s->data = w->pcm;
    s->pcm = (AuPcm){ w->pcm, w->frames, w->rate, w->channels, w->loop, w->loop_start };
    // ref: ogws SoundArchivePlayer (SetInitialVolume(volume / 127)) and WsdPlayer::UpdateChannel (the
    // wave sound's pan: (pan - 64) / 63, its pitch); the note's volume and pan as well (all 127 / 64 in
    // Brawl's fighters)
    s->vol = MIX_GAIN * ((f32)s->info.volume / 127.0F) * ((f32)(w->note_volume ? w->note_volume : 127) / 127.0F);
    f32 pan = (f32)((s32)w->pan - 64) / 63.0F + (f32)((s32)w->note_pan - 64) / 63.0F;
    pan = pan < -1.0F ? -1.0F : pan > 1.0F ? 1.0F : pan;
    s->pan = 0.5F + 0.5F * pan;
    s->pitch = w->pitch;
    s->release = brsar_release_frames(w->release);
    memcpy(s->fx_send, w->fx_send, sizeof s->fx_send);
}

// The sound `id`, decoded on first use (its group loaded if it wasn't). NULL if it isn't a wave sound
// this archive has.
static Snd *sound_get(BrawlAudio *ba, s32 id)
{
    if (id < 0 || (u32)id >= ba->rsar.nsounds) return NULL;
    if (ba->snd_state[id]) return ba->snd_state[id] == 1 ? ba->snd[id] : NULL;
    BrsarSound info;
    ba->snd_state[id] = 2;
    if (!brsar_sound(&ba->rsar, (u32)id, &info) || info.type != BRSAR_WAVE || info.wsd < 0) return NULL;
    u32 g, idx;
    for (u32 k = 0; brsar_file_pos(&ba->rsar, info.file, k, &g, &idx); k++) {
        u32 file, off, size, woff, wsize;
        if (!brsar_group_item(&ba->rsar, g, idx, &file, &off, &size, &woff, &wsize) || file != info.file) continue;
        Group *gr = group_load(ba, g);
        if (!gr) {
            if (ba->grp[g].state == 0) ba->snd_state[id] = 0;   // on its way: try again
            continue;
        }
        if ((u64)off + size > gr->size || (u64)woff + wsize > gr->wsize) continue;
        BrsarWave w;
        if (!brsar_rwsd_decode(gr->blob + 8 + off, size, gr->blob + 8 + gr->size + woff, wsize, info.wsd, &w)) continue;
        Snd *s = calloc(1, sizeof *s);
        s->info = info;
        s->voice = info.name && !strncmp(info.name, "snd_vc_", 7);
        fill_pcm(s, &w);
        ba->snd[id] = s;
        ba->snd_state[id] = 1;
        return s;
    }
    return NULL;
}

s32 brawl_audio_sound_info(BrawlAudio *ba, s32 id, u32 *frames, u32 *rate, u64 *checksum)
{
    Snd *s = sound_get(ba, id);
    if (!s) return 0;
    if (frames) *frames = s->pcm.frames;
    if (rate) *rate = s->pcm.rate;
    if (checksum) *checksum = sm_hash64(s->pcm.data, (size_t)s->pcm.frames * s->pcm.channels * sizeof(s16), 0);
    return s->pcm.channels;
}

const char *brawl_audio_sound_name(BrawlAudio *ba, s32 id)
{
    BrsarSound info;
    return ba && id >= 0 && brsar_sound(&ba->rsar, (u32)id, &info) ? info.name : NULL;
}

s32 brawl_audio_find_sound(BrawlAudio *ba, const char *name) { return ba ? brsar_find_sound(&ba->rsar, name) : -1; }

u32 brawl_audio_export_prefix(BrawlAudio *ba, const char *prefix, const char *group, AuExportFn fn, void *user)
{
    if (!ba) return 0;
    size_t pl = strlen(prefix);
    u32 n = 0;
    for (u32 id = 0; id < ba->rsar.nsounds; id++) {
        BrsarSound info;
        if (!brsar_sound(&ba->rsar, id, &info) || !info.name || strncasecmp(info.name, prefix, pl) || info.type != BRSAR_WAVE) continue;
        Snd *s = sound_get(ba, (s32)id);
        if (!s || !s->pcm.frames) continue;
        fn(user, group, info.name, &s->pcm);
        n++;
    }
    return n;
}

// ref: the hit sounds by the hitbox's sound type and level (brawl_sound_hit; claim brawl.sound.hit-se):
// the common sounds of group 0 by name (snd_se_common_<kind>_s/_m/_l/_ll), levels a kind lacks taking
// its loudest.
static void hit_table(BrawlAudio *ba)
{
    static const struct { u8 type; const char *base; } kHit[] = {
        { 1, "punch_hit" }, { 2, "kick_hit" },   { 3, "sword_hit" }, { 7, "Electric_hit" }, { 8, "fire" },
        { 9, "Water_hit" }, { 11, "bomb" },      { 16, "Magic_hit" }, { 13, "punch_hit" },  { 14, "kick_hit" },
        { 18, "punch_hit" }, { 20, "kick_hit" }, { 22, "Magic_hit" },
    };
    static const char *const kLevel[4] = { "s", "m", "l", "ll" };
    for (u32 t = 0; t < 32; t++)
        for (u32 l = 0; l < 4; l++) ba->hit_se[t][l] = -1;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kHit); i++) {
        s32 last = -1;
        for (u32 l = 0; l < 4; l++) {
            char name[64];
            snprintf(name, sizeof name, "snd_se_common_%s_%s", kHit[i].base, kLevel[l]);
            s32 id = brsar_find_sound(&ba->rsar, name);
            if (id >= 0) last = id;
            ba->hit_se[kHit[i].type][l] = last;
        }
    }
    // ref: soSoundModuleImpl::playDamageSE (0x80761600) reads the game's own table (the common data at 0x80AD72D8, 16 bytes a type: the four levels' brsar ids,
    // -1 none); these are its rows for types 1..28 (read off a RAM dump), taking the loudest level a row lacks. They replace the name guesses above: the Dedede
    // hammer's type 15 (snd_se_dedede_hammer_Attack_*: 949 948 946 947) was a punch, and so were the character-specific rows (13 Snake, 14 Ike, 18..21 Peach, 22 Lucario, 24..27 Mario, Luigi, Ness) and 4 (coin), 6 (Harisen), 17 (green shell); types 0, 10 and 12 play nothing (claim brawl.sound.hit-se-table).
    {
        static const s16 kGame[29][4] = {
            { -1, -1, -1, -1 },        { 59, 60, 61, -1 },       { 62, 63, 64, -1 },       { 65, 66, 67, -1 },       { 232, 232, 232, 232 },
            { 8068, 8067, 8066, -1 },  { 8076, 8075, 8073, -1 }, { 121, 122, 123, 124 },   { 75, 76, 77, -1 },       { 170, 171, 172, 173 },
            { -1, -1, -1, -1 },        { 198, 199, 200, 201 },   { -1, -1, -1, -1 },       { 6410, 6409, 6407, 6408 }, { 5864, 5863, 5861, 5861 },
            { 949, 948, 946, 947 },    { 117, 118, 119, 120 },   { 8102, 8102, 8102, 8102 }, { 3867, 3867, 3867, 3867 }, { 3868, 3868, 3868, 3868 },
            { 3869, 3869, 3869, 3869 }, { 3870, 3870, 3870, 3870 }, { 5773, 5772, 5770, 5771 }, { 4394, 4394, 4394, 4394 }, { 310, 310, 310, 310 },
            { 288, 288, 288, 288 },    { 3449, 3449, 3449, 3449 }, { 3701, 3701, 3701, 3701 }, { 204, 205, 206, 207 },
        };
        for (u32 t = 0; t < 29; t++) {
            s32 last = -1;
            for (u32 l = 0; l < 4; l++) {
                if (kGame[t][l] >= 0) last = kGame[t][l];
                ba->hit_se[t][l] = last;
            }
        }
    }
    // type 5 (bat: Jigglypuff's Rest) is the home-run bat's hit, snd_se_item_HomeRunBat_s/m/l (no ll: l); claim brawl.sound.hit-se-bat
    {
        static const char *const kBat[4] = { "snd_se_item_HomeRunBat_s", "snd_se_item_HomeRunBat_m", "snd_se_item_HomeRunBat_l", "snd_se_item_HomeRunBat_l" };
        for (u32 l = 0; l < 4; l++) ba->hit_se[5][l] = brsar_find_sound(&ba->rsar, kBat[l]);
    }
    // the other kinds (coin, paper, thud, ... and the unmapped ones) as a punch; 0 ("unique") has none
    for (u32 t = 1; t < 32; t++)
        for (u32 l = 0; l < 4 && t != 10 && t != 12; l++)
            if (ba->hit_se[t][l] < 0) ba->hit_se[t][l] = ba->hit_se[1][l];
}

s32 brawl_audio_hit_id(const BrawlAudio *ba, u32 type, u32 level) { return ba && type < 32 && level < 4 ? ba->hit_se[type][level] : -1; }

s32 brawl_audio_hit_event_id(const BrawlAudio *ba, const u32 *a, u32 nargs)
{
    if (nargs < 2 || a[0] == 0) return -1;   // (type 0: playHitSE plays nothing)
    if (nargs >= 5 && a[4]) return 15;       // (no power: soSoundModuleImpl::playHitSE's playSE(15))
    return brawl_audio_hit_id(ba, a[0], a[1]);
}

// --- the stage music -------------------------------------------------------------------------------------

// ref: the stages' My Music lists in snd_bgm.dat (their main songs: 0 Battlefield's, 1 Final Destination's,
// 2 Delfino Plaza's, 3 Luigi's Mansion's, 13 Yoshi's Island's, 15 Lylat Cruise's, 16 Pokemon Stadium 2's, 27 Smashville's,
// 30 PictoChat's, 41 the Melee Pokemon Stadium's; claim brawl.sound.stage-music).
// Hanenbow (list 31) is left out on purpose: the stage plays no music, only the notes its creatures and leaves sound (claim brawl.stage.plankton-no-music).
static const struct { const char *stage; u8 list; } kStageList[] = {
    { "BATTLEFIELD", 0 },    { "FINAL", 1 },      { "CRAYON", 13 },         { "STARFOX_GDIFF", 15 },
    { "STADIUM_en", 16 },    { "VILLAGE_00_en", 27 }, { "DXPSTADIUM_en", 41 }, { "NORFAIR", 11 }, { "GREENHILL", 29 },
    { "DOLPIC", 2 },         { "MANSION", 3 },        { "PICTCHAT_en", 30 },   // (tools/inventory/inv_brawl.py kBrawlStages' lists)
};

static bool stage_eq(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        char x = *a >= 'a' && *a <= 'z' ? (char)(*a - 32) : *a, y = *b >= 'a' && *b <= 'z' ? (char)(*b - 32) : *b;
        if (x != y) return false;
    }
    return !*a && !*b;
}

static s32 song_by_stem(const BrawlAudio *ba, const char *stem);

// An adventure level's own song, by its stream's stem: level 420101 (Tabuu's arena, The Great Maze's end) starts sound 10277, snd_bgm_Y07_ADV07
// (strm/Y07.brstm, "Boss Battle Song 2"): ref: the game's trace, sndSystem::startBGM (0x800741EC) at the level's frame 89 with r4 = 0x2825 (claim
// brawl.tabuu.music). Matched by the stage name's start (420101 and its giant-form part 420101_2).
static const struct { const char *stage; const char *stem; } kAdvSong[] = {
    { "adv/420101", "Y07" },
};

s32 brawl_audio_stage_song(BrawlAudio *ba, const char *stage)
{
    if (!ba || !stage) return -1;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kAdvSong); i++)
        if (!strncmp(stage, kAdvSong[i].stage, strlen(kAdvSong[i].stage))) return song_by_stem(ba, kAdvSong[i].stem);
    s32 list = -1;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kStageList); i++)
        if (stage_eq(kStageList[i].stage, stage)) list = kStageList[i].list;
    if (list < 0) return -1;
    u32 size = 0;
    sm_lock(SM_GAME_BRAWL);
    u8 *dat = brawl_fs() ? brawl_fs_read(brawl_fs(), "sound/bgmdata/snd_bgm.dat", &size) : NULL;
    sm_unlock(SM_GAME_BRAWL);
    s32 song = dat ? brawl_bgm_list_main(dat, size, (u32)list) : -1;
    free(dat);
    return song;
}

// A stream sound by its BRSTM's stem ("X04": sound/strm/X04.brstm; the inventory's track id), -1 none.
static s32 song_by_stem(const BrawlAudio *ba, const char *stem)
{
    char want[80];
    snprintf(want, sizeof want, "strm/%s.brstm", stem);
    for (u32 id = 0; id < ba->rsar.nsounds; id++) {
        BrsarSound info;
        if (!brsar_sound(&ba->rsar, id, &info) || info.type != BRSAR_STRM) continue;
        const char *rel = brsar_file_path(&ba->rsar, info.file);
        if (rel && stage_eq(rel, want)) return (s32)id;
    }
    fprintf(stderr, "brawl audio: no stream %s\n", want);
    return -1;
}

static void play_song(BrawlAudio *ba, s32 song)
{
    BrsarSound info;
    if (song < 0 || song == ba->song || !brsar_sound(&ba->rsar, (u32)song, &info) || info.type != BRSAR_STRM) return;
    const char *rel = brsar_file_path(&ba->rsar, info.file);
    if (!rel) return;
    char path[96];
    snprintf(path, sizeof path, "sound/%s", rel);
    u32 size = 0;
    sm_lock(SM_GAME_BRAWL);
    u8 *f = brawl_fs() ? brawl_fs_read(brawl_fs(), path, &size) : NULL;   // streamed from memory, compressed
    sm_unlock(SM_GAME_BRAWL);
    if (!f) return;
    BrstmStream bs;
    if (!brstm_open(&bs, f, size)) {
        free(f);
        return;
    }
    if (ba->music_mine) au_music_stop(ba->mix, 0);
    brstm_close(&ba->bs);
    free(ba->strm);
    ba->strm = f;
    ba->strm_size = size;
    ba->bs = bs;
    ba->song = song;
    const char *base = strrchr(rel, '/');
    snprintf(ba->song_stem, sizeof ba->song_stem, "%s", base ? base + 1 : rel);
    char *dot = strrchr(ba->song_stem, '.');
    if (dot) *dot = 0;
    ba->music_vol = MIX_GAIN * (f32)info.volume / 127.0F;
    AuStream s = { &ba->bs, ba->bs.rate, brstm_read };
    au_music_play(ba->mix, &s, ba->music_vol, AU_RATE / 20);
    ba->music_mine = true;
}

bool brawl_audio_play_song(BrawlAudio *ba, const char *stem)
{
    if (!ba || !stem || !ba->mix) return false;
    s32 song = song_by_stem(ba, stem);
    if (song < 0) return false;
    ba->song = -1;   // (play_song skips the song that already plays)
    play_song(ba, song);
    return ba->song == song;
}


// --- playing ---------------------------------------------------------------------------------------------

static bool inst_alive(const BrawlAudio *ba, const Inst *in) { return in->active && au_voice_alive(ba->mix, in->voice); }

static void inst_end(BrawlAudio *ba, Inst *in, bool fast)
{
    if (in->voice) {
        if (fast) au_voice_cancel(ba->mix, in->voice);
        else au_voice_release(ba->mix, in->voice, in->release > AU_CANCEL_FRAMES * 2 ? in->release : AU_CANCEL_FRAMES * 2);
    }
    in->active = 0;
}

// ref: ogws SoundPlayer::CheckPlayableSoundCount: at the player's cap the lowest-priority sound (the
// oldest of equals) gives way unless it outranks the new one.
static bool make_room(BrawlAudio *ba, u32 player, u8 prio)
{
    u32 max = brsar_player_max(&ba->rsar, player), n = 0;
    if (!max) return true;
    Inst *low = NULL;
    for (u32 i = 0; i < MAX_INST; i++) {
        Inst *in = &ba->inst[i];
        if (!in->active) continue;
        if (!inst_alive(ba, in)) {
            in->active = 0;
            continue;
        }
        if (in->player != player) continue;
        n++;
        if (!low || in->prio < low->prio || (in->prio == low->prio && in->key_tick < low->key_tick)) low = in;
    }
    if (n < max) return true;
    if (!low || prio < low->prio) return false;
    inst_end(ba, low, true);
    return true;
}

static Inst *inst_new(BrawlAudio *ba)
{
    Inst *old = NULL;
    for (u32 i = 0; i < MAX_INST; i++) {
        Inst *in = &ba->inst[i];
        if (!in->active || !inst_alive(ba, in)) {
            in->active = 0;
            return in;
        }
        if (!old || in->key_tick < old->key_tick) old = in;
    }
    if (old) inst_end(ba, old, true);
    return old;
}

static void learn(BrawlAudio *ba, s32 entity, s32 kind, s32 status)
{
    if (entity < 0 || entity >= AU_MAX_ENTITIES) return;
    if (kind >= 0 && kind < MAX_KIND) ba->ent_kind[entity] = (s8)kind;
    if (status >= 0) ba->ent_status[entity] = status;
}

// How a sound reaches the aux buses (the narrator's calls only, yet: divergence brawl.audio.aux-sfx).
enum { FX_NONE, FX_MATCH, FX_MENU };   // FX_MATCH: the stage is up (A too); FX_MENU: the results (B and C)

static void play_fx(BrawlAudio *ba, const FxInst *fi, s32 id, bool transient, s32 status, u32 fx)
{
    Snd *s = sound_get(ba, id);
    static int log = -1;   // SM_SFX_LOG=1: each sound asked for on stderr (tick, entity, id, name; "-" when it has no wave)
    if (log < 0) log = getenv("SM_SFX_LOG") != NULL;
    if (log) fprintf(stderr, "sfx: tick %u ent %d id %d %s%s\n", (unsigned)fi->tick, fi->ev.entity, (int)id, brawl_audio_sound_name(ba, id) ? brawl_audio_sound_name(ba, id) : "?", s && s->pcm.frames ? "" : " -");
    if (!s || !s->pcm.frames) return;
    if (!make_room(ba, s->info.player, s->info.player_prio)) return;
    Inst *in = inst_new(ba);
    if (!in) return;
    // 3D pan unless the sound opts out of it (PARAM_UPDATE_PAN, flags bit 1)
    f32 pos = s->info.flags3d != 0xFFFFFFFFu && !(s->info.flags3d & 2) ? 0.45F : 0.0F;
    AuVoiceDesc d = { &s->pcm, s->vol, s->pan, s->pitch, s->voice ? AU_BUS_VOICE : AU_BUS_SFX, s->info.player_prio,
                      fi->ev.entity, pos, (u32)(in - ba->inst), 0, 0 };
    ba->cause.id = (u32)id;
    au_label_apply(&d, &ba->cause, brawl_audio_sound_name(ba, id));
    u32 h = au_voice_start(ba->mix, &d);
    if (!h) return;
    if (fx != FX_NONE)
        for (u32 k = 0; k < 3; k++) {
            // ref: ogws WsdPlayer::UpdateChannel (the info's send / 127 + the player's), Voice::CalcMixParam (A to 1)
            f32 send = (f32)s->fx_send[k] / 127.0F;
            if (k == 0) send = fx == FX_MATCH ? send + ba->effect_vol : 0.0F;
            au_voice_send(ba->mix, h, k, ba->aux[k], send > 1.0F ? 1.0F : send);
        }
    memset(in, 0, sizeof *in);
    in->active = 1;
    in->transient = transient;
    in->loop = s->pcm.loop;
    in->bus = (u8)d.bus;
    in->prio = s->info.player_prio;
    in->id = (u32)id;
    in->player = s->info.player;
    in->owner = fi->ev.entity;
    in->status = status;
    in->voice = h;
    in->release = s->release;
    in->key_tick = fi->tick;
    in->key_seq = fi->ev.seq;
    in->cause = fi->user;
}

static void play(BrawlAudio *ba, const FxInst *fi, s32 id, bool transient, s32 status) { play_fx(ba, fi, id, transient, status, FX_NONE); }

// A presentation-local roll, keyed by the event so a resim's re-emission picks the same.
static u32 event_hash(const FxInst *fi)
{
    u32 h = (u32)fi->tick * 2654435761u ^ (u32)fi->ev.entity * 40503u ^ fi->ev.seq * 97u;
    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    return h;
}

s32 brawl_audio_voice_id(BrawlAudio *ba, s32 kind, u32 list, u32 roll)
{
    Lists *l = ba ? lists_load(ba, kind) : NULL;
    if (!l || list >= l->n) return -1;
    u32 n = l->start[list + 1] - l->start[list];
    if (!n) return -1;
    u32 id = l->ids[l->start[list] + roll % n];
    return id == 0xFFFFFFFFu ? -1 : (s32)id;
}

s32 brawl_audio_voice_event_id(BrawlAudio *ba, s32 kind, u32 list, u32 arg, u32 event)
{
    Lists *l = ba ? lists_load(ba, kind) : NULL;
    if (!l || list >= l->n) return -1;
    u32 n = l->start[list + 1] - l->start[list];
    if (!n) return -1;
    u32 k = event == 0x0C00u ? arg % n : (u32)(((u64)(arg & 0x7FFFFFFFu) * n) >> 31);
    u32 id = l->ids[l->start[list] + k];
    return id == 0xFFFFFFFFu ? -1 : (s32)id;
}

static bool older(const Inst *in, const FxInst *stop)
{
    return in->key_tick < stop->tick || (in->key_tick == stop->tick && in->key_seq < stop->ev.seq);
}

// A stop: the owner's matching sounds older than it duck until it is final (au_fx.h).
static void spawn_stop(BrawlAudio *ba, FxInst *fi, u32 mode, u32 arg)
{
    Stop *st = NULL;
    for (u32 i = 0; i < MAX_STOPS && !st; i++)
        if (!ba->stop[i].active) st = &ba->stop[i];
    if (!st) return;
    memset(st, 0, sizeof *st);
    for (u32 i = 0; i < MAX_INST; i++) {
        Inst *in = &ba->inst[i];
        if (!in->active || in->owner != fi->ev.entity || !older(in, fi)) continue;
        bool hit = mode == BSTOP_OWNER ? true
                 : mode == BSTOP_ID ? in->id == arg
                 : mode == BSTOP_GONE ? in->transient || in->loop
                 : mode == BSTOP_STATUS ? in->transient
                 : !in->transient && in->loop && in->status != (s32)arg;
        if (!hit) continue;
        in->ducked++;
        au_voice_duck(ba->mix, in->voice, true);
        st->inst[st->n++] = (u16)i;
    }
    if (!st->n) return;   // nothing to stop: no slot held
    st->active = 1;
    st->cause = fi->user = ++ba->next_cause;
}

static Stop *stop_of(BrawlAudio *ba, u32 cause)
{
    for (u32 i = 0; i < MAX_STOPS; i++)
        if (ba->stop[i].active && ba->stop[i].cause == cause) return &ba->stop[i];
    return NULL;
}

// --- the fx hooks -----------------------------------------------------------------------------------------

// The raw PSA sound events (brawl_psa.c's BRAWL_SOP_COSMETIC from the main thread and action scripts):
// kind = module << 8 | code, args = {event word, branch target, (type, value) pairs}.
static bool raw_sound(u32 kind) { return kind >= 0x0A00 && kind <= 0x0A0A && kind != 0x0A06; }

// The narrator's name for a fighter kind (ftKind, kBrawlFighters' kind): its sound in the archive, NULL none. The
// archive names one snd_se_narration_characall_<name> per select-screen character (the Pokemon Trainer's three
// Pokemon and the Trainer each, the Ice Climbers once, the Fighting Alloy Team once); Giga Bowser and Wario-Man
// have none. Mapped by the sounds' names (no decomp: claim brawl.audio.characall).
const char *brawl_audio_name_sound(s32 kind)
{
#define CHARACALL "snd_se_narration_characall_"
    static const struct { const char *kind, *sound; } kNames[] = {
        { "mario", CHARACALL "mario" }, { "donkey", CHARACALL "Donkey" }, { "link", CHARACALL "Link" },
        { "samus", CHARACALL "Samus" }, { "yoshi", CHARACALL "Yoshi" }, { "kirby", CHARACALL "Kirby" },
        { "fox", CHARACALL "Fox" }, { "pikachu", CHARACALL "Pikachu" }, { "luigi", CHARACALL "Luigi" },
        { "captain", CHARACALL "Captain" }, { "ness", CHARACALL "Ness" }, { "koopa", CHARACALL "Koopa" },
        { "peach", CHARACALL "Peach" }, { "zelda", CHARACALL "Zelda" }, { "sheik", CHARACALL "Shiek" },
        { "popo", CHARACALL "Iceclimber" }, { "nana", CHARACALL "Iceclimber" }, { "marth", CHARACALL "Marth" },
        { "gamewatch", CHARACALL "GameWatch" }, { "falco", CHARACALL "Falco" }, { "ganon", CHARACALL "Ganon" },
        { "wario", CHARACALL "Wario" }, { "metaknight", CHARACALL "Metaknight" }, { "pit", CHARACALL "Pit" },
        { "szerosuit", CHARACALL "SZerosuit" }, { "pikmin", CHARACALL "Pikmin" }, { "lucas", CHARACALL "Lucas" },
        { "diddy", CHARACALL "Diddy" }, { "poketrainer", CHARACALL "PokeTrainer" }, { "pokelizardon", CHARACALL "PokeLizardon" },
        { "pokezenigame", CHARACALL "PokeZenigame" }, { "pokefushigisou", CHARACALL "PokeFushigisou" }, { "dedede", CHARACALL "Dedede" },
        { "lucario", CHARACALL "Lucario" }, { "ike", CHARACALL "Ike" }, { "robot", CHARACALL "Robot" },
        { "purin", CHARACALL "Purin" }, { "toonlink", CHARACALL "Toonlink" }, { "wolf", CHARACALL "Wolf" },
        { "snake", CHARACALL "Snake" }, { "sonic", CHARACALL "Sonic" }, { "zako_boy", CHARACALL "Zako" },
        { "zako_girl", CHARACALL "Zako" }, { "zako_child", CHARACALL "Zako" }, { "zako_ball", CHARACALL "Zako" },
    };
#undef CHARACALL
    const BrawlFighterFiles *ff = fighter_files(kind);
    for (u32 i = 0; ff && i < sizeof kNames / sizeof kNames[0]; i++)
        if (!strcmp(kNames[i].kind, ff->name)) return kNames[i].sound;
    return NULL;
}

static bool want(void *self, const SimEvent *ev)
{
    (void)self;
    if (ev->game != SM_GAME_BRAWL) return false;
    if ((ev->kind >= BRAWL_EV_SFX && ev->kind <= BRAWL_EV_HIT_SFX) || ev->kind == SM_EV_NARRATE) return true;
    return raw_sound(ev->kind) || ev->kind == 0x0A06 || brawl_voice_list(ev->kind) >= 0;
}

static void spawn(void *self, FxInst *fi)
{
    BrawlAudio *ba = self;
    const u32 *a = fi->ev.args;
    s32 ent = fi->ev.entity;
    u32 kind = fi->ev.kind;
    if (kind != BRAWL_EV_SFX_STOP && kind != 0x0A03 && kind != 0x0A06) fi->user = ++ba->next_cause;
    if (kind == BRAWL_EV_HIT_SFX)
        au_cause_take(&ba->cause, &kBrawlLabels, &fi->ev, AU_HINT_HIT, 0, fi->ev.nargs >= 2 ? (s32)a[1] : -1, 4, (s32)a[0]);
    else
        au_cause_take(&ba->cause, &kBrawlLabels, &fi->ev,
                      kind == SM_EV_NARRATE ? AU_LABEL_NARRATOR : kind == BRAWL_EV_VOICE || brawl_voice_list(kind) >= 0 ? AU_LABEL_VOICE : 0, 0, -1, 0, -1);
    switch (kind) {
    case BRAWL_EV_SFX:
        learn(ba, ent, (s32)a[BSFX_KIND], (s32)a[BSFX_STATUS]);
        play(ba, fi, (s32)a[BSFX_ID], (a[BSFX_FLAGS] & BSFX_F_TRANSIENT) != 0, (s32)a[BSFX_STATUS]);
        break;
    case BRAWL_EV_SFX_STOP:
        if (a[0] == BSTOP_MOTION || a[0] == BSTOP_STATUS) learn(ba, ent, -1, (s32)a[1]);
        spawn_stop(ba, fi, a[0], a[1]);
        break;
    case BRAWL_EV_VOICE: {
        learn(ba, ent, (s32)a[2], -1);
        play(ba, fi, brawl_audio_voice_event_id(ba, (s32)a[2], a[0], a[1], a[3]), false, -1);
        break;
    }
    case BRAWL_EV_HIT_SFX:
        play(ba, fi, brawl_audio_hit_event_id(ba, a, fi->ev.nargs), false, -1);
        break;
    case SM_EV_NARRATE: {   // the narrator (snd_group_narration_melee); a name loads its sound when first called
        // the results' calls come after the stage is gone (Stage::~Stage clears AUX A): B and C only
        bool results = a[0] == SM_CALL_NAME || a[0] == SM_CALL_WINNER_IS || a[0] == SM_CALL_NO_CONTEST || a[0] == SM_CALL_WINS;
        u32 fx = results ? FX_MENU : FX_MATCH;
        if (a[0] == SM_CALL_NAME) {
            const char *nm = fi->ev.nargs >= 3 && a[1] == SM_GAME_BRAWL ? brawl_audio_name_sound((s32)a[2]) : NULL;
            if (nm) play_fx(ba, fi, brsar_find_sound(&ba->rsar, nm), false, -1, fx);
        } else if (a[0] < SM_CALL_COUNT && ba->call[a[0]] >= 0) {
            play_fx(ba, fi, ba->call[a[0]], false, -1, fx);
        }
        break;
    }
    default: {
        s32 st = ent >= 0 && ent < AU_MAX_ENTITIES ? ba->ent_status[ent] : -1;
        s32 list = brawl_voice_list(kind);
        if (list >= 0) {   // a raw voice clip: its fighter as its events said, the pick keyed by the event
            s32 k = ent >= 0 && ent < AU_MAX_ENTITIES ? ba->ent_kind[ent] : -1;
            play(ba, fi, brawl_audio_voice_id(ba, k, (u32)list, event_hash(fi) >> 8), false, st);
        } else if (kind == 0x0A03) {
            if (fi->ev.nargs >= 4) spawn_stop(ba, fi, BSTOP_ID, a[3]);
        } else if (kind == 0x0A06) {   // stopStatusSE (soSoundModuleImpl::notifyEventAnimCmd case 6): the owner's status sounds (Tabuu's MachineGun rapid fire)
            spawn_stop(ba, fi, BSTOP_STATUS, 0xFFFFFFFFu);
        } else if (raw_sound(kind) && fi->ev.nargs >= 4 && a[2] == 0) {
            // the first fighter's Entry sound of the match's first tick is never heard in the game (probe, tests/brawl_fx/entry_*: every port-0 fighter lacks the
            // sound its Entry script starts on frame 0, port 1's plays at its own start); the sound system is not up yet. Entity 0 is port 0. claim brawl.entry.tick0-sound
            if (fi->ev.tick == 0 && ent == 0) break;
            play(ba, fi, (s32)a[3], kind == 0x0A02, st);
        }
        break;
    }
    }
}

static void cancel(void *self, FxInst *fi)
{
    BrawlAudio *ba = self;
    if (!fi->user) return;
    if (fi->ev.kind == BRAWL_EV_SFX_STOP || fi->ev.kind == 0x0A03 || fi->ev.kind == 0x0A06) {   // a mispredicted stop: its sounds come back
        Stop *st = stop_of(ba, fi->user);
        if (!st) return;
        for (u32 k = 0; k < st->n; k++) {
            Inst *in = &ba->inst[st->inst[k]];
            if (!in->active || !in->ducked) continue;
            in->ducked--;
            au_voice_duck(ba->mix, in->voice, false);
        }
        st->active = 0;
        return;
    }
    for (u32 i = 0; i < MAX_INST; i++) {   // a mispredicted sound: 2 ms out
        Inst *in = &ba->inst[i];
        if (in->active && in->cause == fi->user) inst_end(ba, in, true);
    }
}

static void final(void *self, FxInst *fi)
{
    BrawlAudio *ba = self;
    if ((fi->ev.kind != BRAWL_EV_SFX_STOP && fi->ev.kind != 0x0A03 && fi->ev.kind != 0x0A06) || !fi->user) return;
    Stop *st = stop_of(ba, fi->user);
    if (!st) return;
    for (u32 k = 0; k < st->n; k++) {   // the stop happened: the sound keys off (its note's release)
        Inst *in = &ba->inst[st->inst[k]];
        if (!in->active) continue;
        if (getenv("SM_SFX_LOG") && au_voice_alive(ba->mix, in->voice))
            fprintf(stderr, "sfx: tick %u ent %d id %u stopped (mode %u, started tick %llu)\n", (unsigned)fi->tick, fi->ev.entity, in->id, fi->ev.args[0], (unsigned long long)in->key_tick);
        au_voice_duck(ba->mix, in->voice, false);
        inst_end(ba, in, false);
        in->ducked = 0;
    }
    st->active = 0;
}

static void destroy(void *self) { brawl_audio_destroy(self); }

// The stream for its loudness measure (au_musnorm.h): a fresh BRSTM reader, unlooped, over the caller's copy.
static void *strm_measure_open(const u8 *b, size_t n, AuStream *s)
{
    BrstmStream *bs = calloc(1, sizeof *bs);
    if (!bs || n > 0xFFFFFFFFu || !brstm_open(bs, b, (u32)n)) {
        free(bs);
        return NULL;
    }
    bs->loop = 0;
    *s = (AuStream){ bs, bs->rate, brstm_read };
    return bs;
}

static void strm_measure_close(void *h)
{
    brstm_close(h);
    free(h);
}

static bool music(void *self, AuMusicSource *out)
{
    BrawlAudio *ba = self;
    if (!ba->music_mine || !ba->strm || !ba->song_stem[0] || !ba->mix->music_on || ba->mix->music.user != &ba->bs) return false;
    *out = (AuMusicSource){ "brawl", ba->song_stem, brawl_source(), ba->strm, ba->strm_size, ba->mix->music_vol,
                            strm_measure_open, strm_measure_close };
    return true;
}

static bool cue_song(void *self, const char *song) { return brawl_audio_play_song(self, song); }

AuGame brawl_audio_game(BrawlAudio *ba)
{
    AuGame g = { ba, want, spawn, cancel, final, destroy, music, cue_song, NULL, NULL };
    return g;
}

u32 brawl_audio_live_loops(const BrawlAudio *ba, FILE *f)
{
    u32 n = 0;
    for (u32 i = 0; ba && i < MAX_INST; i++) {
        const Inst *in = &ba->inst[i];
        if (!in->active || !in->loop || !au_voice_alive(ba->mix, in->voice)) continue;
        n++;
        if (f) fprintf(f, "loop playing: id %u %s owner %d since tick %llu%s\n", in->id, brawl_audio_sound_name((BrawlAudio *)ba, (s32)in->id) ? brawl_audio_sound_name((BrawlAudio *)ba, (s32)in->id) : "?",
                       in->owner, (unsigned long long)in->key_tick, in->transient ? " (0A 02)" : "");
    }
    return n;
}

s32 brawl_audio_active(const BrawlAudio *ba)
{
    s32 n = 0;
    for (u32 i = 0; ba && i < MAX_INST; i++) n += ba->inst[i].active && au_voice_alive(ba->mix, ba->inst[i].voice);
    return n;
}

// --- setup ------------------------------------------------------------------------------------------------

// A fighter's sound group (snd_group_chara_<name>, the names' case aside), where its name isn't the
// group's.
static const char *group_name(const BrawlFighterFiles *ff)
{
    static const struct { const char *fighter, *group; } kAlias[] = {
        { "sheik", "Zelda" },       { "popo", "Iceclimber" }, { "nana", "Iceclimber" }, { "szerosuit", "Samus" },
        { "gkoopa", "Koopa" },      { "warioman", "Wario" },
    };
    for (u32 i = 0; i < SM_ARRAY_COUNT(kAlias); i++)
        if (!strcmp(ff->name, kAlias[i].fighter)) return kAlias[i].group;
    return ff->name;
}

static s32 fighter_group(const BrawlAudio *ba, s32 kind)
{
    const BrawlFighterFiles *ff = fighter_files(kind);
    if (!ff) return -1;
    char name[64];
    snprintf(name, sizeof name, "snd_group_chara_%s", group_name(ff));
    return brsar_find_group(&ba->rsar, name, true);
}

// --- the aux effects (claims brawl.audio.aux-*) -------------------------------------------------------------

// sndSystem::__ct's effects, appended at boot and never changed (read live from a match's sndSystem, 0x90e60820 at
// tick 300 of tests: +0x8B8 FxReverbHi on AUX B, +0xAD0 FxDelay on AUX C).
static const AuAuxDesc kAuxB = { { { AU_AUX_AX_REVERB, { 0.0F, 1.5F, 0.6F, 0.4F, 0.1F, 1.0F } } }, 1.0F };
static const AuAuxDesc kAuxC = { { { AU_AUX_AX_DELAY, { 200.0F, 0.3F, 1.0F } } }, 1.0F };

void brawl_audio_menu_fx(AuAuxDesc bus[3], f32 send[3])
{
    memset(bus, 0, sizeof(AuAuxDesc) * 3);
    bus[1] = kAuxB;
    bus[2] = kAuxC;
    // the narrator's RWSD sends (every snd_se_narration_* / snd_se_menu_Narration_* / characall sound: 0, 49, 23)
    send[0] = 0.0F;
    send[1] = 49.0F / 127.0F;
    send[2] = 23.0F / 127.0F;
}

// A stage's sound parameters: the first STPM entry's bytes 0xE4..0xF3 in the stage's .pac (Stage::setSoundParameters
// reads them at param + 0xC0..0xCF; the param block is the entry + 0x24). Cached as the 16 bytes.
#define STPM_SOUND 0xE4

static bool build_stpm(void *user, SmWriter *out, char *err, size_t errlen)
{
    const char *name = user;
    const BrawlFs *fs = brawl_fs();
    char path[128];
    brawl_stage_path(name, path, sizeof path);
    u32 n = 0;
    sm_lock(SM_GAME_BRAWL);
    u8 *file = fs ? brawl_fs_read(fs, path, &n) : NULL;
    sm_unlock(SM_GAME_BRAWL);
    BrawlArc top;
    bool found = false;
    if (file && brawl_arc_parse(file, n, &top)) {
        for (u32 i = 0; i < top.nchildren && !found; i++) {
            u8 *owned;
            u32 sz;
            const u8 *b = brawl_arc_child_bytes(&top, i, &sz, &owned);
            BrawlArc in;
            if (b && sz >= 4 && !memcmp(b, "ARC", 4) && brawl_arc_parse(b, sz, &in)) {
                for (u32 j = 0; j < in.nchildren && !found; j++) {
                    u8 *o2;
                    u32 s2;
                    const u8 *c = brawl_arc_child_bytes(&in, j, &s2, &o2);
                    // STPM {"STPM", u32 count, 8 bytes, u32 offsets[count]} (BrawlCrate Parameters.cs)
                    if (c && s2 >= 0x14 && !memcmp(c, "STPM", 4) && be_u32(c + 4) >= 1) {
                        u32 e = be_u32(c + 0x10);
                        if ((u64)e + STPM_SOUND + 16 <= s2) {
                            sm_put_bytes(out, c + e + STPM_SOUND, 16);
                            found = true;
                        }
                    }
                    free(o2);
                }
                brawl_arc_free(&in);
            }
            free(owned);
        }
        brawl_arc_free(&top);
    }
    free(file);
    if (!found) snprintf(err, errlen, "%s: no STPM", path);
    return found;
}

// The stage's AUX A effect (Stage::setSoundParameters, 0x8092ea70): bytes {0 reverb on, 1 delay on, 2 effect volume
// %, 3 lowpass (unused), 4 reverb type (its coloration and damping, then overridden), 5 coloration %, 6 damping %,
// 7 pre-delay ms, 8 balance % (the reverb's output gain), 9 delay feedback %, 10 the delay's output gain %, 11, u16 12 reverb time ms,
// u16 14 delay time ms}. The delay is appended first, then the reverb (sndSystem::appendEffect, AUX A).
// False: no effect on A.
static bool stage_fx(const char *stage, AuAuxDesc *d, f32 *effect_vol)
{
    *effect_vol = 0.0F;
    if (!stage) return false;
    char item[96];
    snprintf(item, sizeof item, "stpm/%s", stage);
    u8 *b = NULL;
    size_t n = 0;
    if (!cache_load(item, build_stpm, (void *)stage, &b, &n) || n != 16) {
        free(b);
        return false;
    }
    memset(d, 0, sizeof *d);
    d->gain = 1.0F;
    u32 k = 0;
    if (b[1]) {   // ref: sndSystem::setDelayTime / setDelayFeedback; the output gain is byte 10 (claim brawl.audio.stage-fx)
        f32 ms = (f32)be_u16(b + 14);
        d->stage[k++] = (AuAuxStage){ AU_AUX_AX_DELAY, { ms < 10.0F ? 10.0F : ms, (f32)(b[9] > 100 ? 100 : b[9]) / 100.0F,
                                                         (f32)(b[10] > 100 ? 100 : b[10]) / 100.0F } };
    }
    if (b[0]) {   // ref: setReverbTime (ms / 1000), setReverbBalance, setReverbPreDelay, setReverbColoration / Damping
        f32 ms = (f32)be_u16(b + 12);
        d->stage[k++] = (AuAuxStage){ AU_AUX_AX_REVERB, { (f32)(b[7] > 100 ? 100 : b[7]) / 1000.0F, (ms < 10.0F ? 10.0F : ms) / 1000.0F,
                                                          (f32)(b[5] > 100 ? 100 : b[5]) / 100.0F, (f32)(b[6] > 100 ? 100 : b[6]) / 100.0F,
                                                          0.1F, (f32)(b[8] > 100 ? 100 : b[8]) / 100.0F } };
    }
    *effect_vol = k ? (f32)(b[2] > 100 ? 100 : b[2]) / 100.0F : 0.0F;
    fprintf(stderr, "brawl audio: stage %s's effect: %s%s%s, effect volume %u%% (reverb %u ms, balance %u%%, pre-delay %u ms; delay %u ms, "
            "feedback %u%%, out %u%%)\n", stage, b[1] ? "delay" : "", b[0] && b[1] ? " + " : "", b[0] ? "reverb" : k ? "" : "none", b[2],
            be_u16(b + 12), b[8], b[7], be_u16(b + 14), b[9], b[10]);
    free(b);
    return k > 0;
}

static bool load_meta(Brsar *r)
{
    u8 *b = NULL;
    size_t n = 0;
    if (!cache_load("rsar/meta", build_meta, NULL, &b, &n)) return false;
    if (!brsar_parse(r, b, (u32)n)) {
        brsar_free(r);
        return false;
    }
    return true;
}

BrawlAudio *brawl_audio_create(AuMixer *mix, const AuSetup *setup)
{
    if (!brawl_fs()) return NULL;
    BrawlAudio *ba = calloc(1, sizeof *ba);
    ba->mix = mix;
    ba->song = -1;
    ba->in_create = true;
    for (u32 i = 0; i < AU_MAX_ENTITIES; i++) ba->ent_kind[i] = -1, ba->ent_status[i] = -1;
    if (!load_meta(&ba->rsar)) {
        fprintf(stderr, "brawl audio: no %s; Brawl plays silent\n", BRSAR_PATH);
        brsar_bytes_free();
        free(ba);
        return NULL;
    }
    ba->grp = calloc(ba->rsar.ngroups + 1, sizeof *ba->grp);
    ba->snd = calloc(ba->rsar.nsounds + 1, sizeof *ba->snd);
    ba->snd_state = calloc(ba->rsar.nsounds + 1, 1);
    hit_table(ba);
    // resident: the common sounds (group 0, snd_group_joucyu), and each fighter's group and lists
    group_load(ba, 0);
    for (s32 i = 0; setup && i < setup->nfighters && i < AU_SETUP_FIGHTERS; i++) {
        s32 g = fighter_group(ba, setup->fighter_kinds[i]);
        if (g >= 0) group_load(ba, (u32)g);
        lists_load(ba, setup->fighter_kinds[i]);
    }
    // the narrator's calls for a Brawl stage (the match start's and end's, sm_start.h), resident with their group
    for (u32 c = 0; c < SM_CALL_COUNT; c++) ba->call[c] = -1;
    if (setup && setup->music) {
        static const char *const kCall[SM_CALL_COUNT] = {
            [SM_CALL_READY] = "snd_se_narration_Ready",   [SM_CALL_3] = "snd_se_narration_three",
            [SM_CALL_2] = "snd_se_narration_two",         [SM_CALL_1] = "snd_se_narration_one",
            [SM_CALL_GO] = "snd_se_narration_Go",         [SM_CALL_GAME] = "snd_se_narration_Gameset",
            [SM_CALL_TIME] = "snd_se_narration_Timeup",   [SM_CALL_SUDDEN_DEATH] = "snd_se_narration_SuddenDeath",
            // the results' lines are the menus' (snd_group_menu; claim brawl.audio.characall)
            [SM_CALL_WINNER_IS] = "snd_se_menu_Narration_WinnerIs", [SM_CALL_NO_CONTEST] = "snd_se_menu_Narration_NoContest",
        };
        for (u32 c = 0; c < SM_CALL_COUNT; c++)
            if (kCall[c] && (ba->call[c] = brsar_find_sound(&ba->rsar, kCall[c])) >= 0) sound_get(ba, ba->call[c]);
    }
    brsar_bytes_free();   // the builds are done (a later lazy one reads it again)
    ba->in_create = false;
    if (setup && setup->music) {   // the narrator's aux buses (its calls are a Brawl stage's)
        AuAuxDesc a;
        if (stage_fx(setup->stage_name, &a, &ba->effect_vol)) ba->aux[0] = au_aux_acquire(mix, &a);
        ba->aux[1] = au_aux_acquire(mix, &kAuxB);
        ba->aux[2] = au_aux_acquire(mix, &kAuxC);
    }
    if (setup && setup->music && setup->song) play_song(ba, song_by_stem(ba, setup->song));   // a chosen track (picks)
    else if (setup && setup->music && setup->stage_name) play_song(ba, brawl_audio_stage_song(ba, setup->stage_name));
    return ba;
}

void brawl_audio_destroy(BrawlAudio *ba)
{
    if (!ba) return;
    if (ba->mix) {
        au_voice_kill_all(ba->mix);   // their PCM is ours
        for (u32 k = 0; k < 3; k++) au_aux_release(ba->mix, ba->aux[k]);
        if (ba->music_mine) {
            ba->mix->music.read = NULL;   // and so is the stream's
            ba->mix->music_on = false;
        }
    }
    for (u32 i = 0; i < ba->rsar.nsounds; i++)
        if (ba->snd && ba->snd[i]) {
            free(ba->snd[i]->data);
            free(ba->snd[i]);
        }
    for (u32 g = 0; ba->grp && g < ba->rsar.ngroups; g++) free(ba->grp[g].blob);
    for (u32 k = 0; k < MAX_KIND; k++) free(ba->lists[k].ids);
    free(ba->snd);
    free(ba->snd_state);
    free(ba->grp);
    brstm_close(&ba->bs);
    free(ba->strm);
    brsar_free(&ba->rsar);
    free(ba);
}
