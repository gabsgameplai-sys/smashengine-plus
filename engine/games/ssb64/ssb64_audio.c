// ssb64_audio.c — SSB64's sound, presentation side (see ssb64_audio.h). Not sim code: it runs on the
// frontend's thread between frames and inside the mixer's FGM-tick ticker, and never touches a World.
#include "ssb64_audio.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "au_vadpcm.h"
#include "sm_cache.h"
#include "sm_lock.h"
#include "ssb64_audio_music.h"
#include "ssb64_rom.h"
#include "ssb64_sound.h"
#include "au_label.h"

// --- the sounds' labels (au_label.h) ------------------------------------------------------------------------------------------
// The statuses (nFTCommonStatus*, ssb64_game.h's SSB64_ST_*) as shared groups; the fighters' own from SpecialStart (220). SSB64 has
// no smash charge and no Final Smash.
static u8 ssb64_label_group(s32 st)
{
    if (st >= 220) return AU_GRP_SPECIAL;
    if (st >= 0 && st <= 3) return AU_GRP_DEAD;          // DeadDown .. DeadUpFall
    if (st == 5) return AU_GRP_ENTRY;
    if (st >= 11 && st <= 19) return AU_GRP_MOVE;        // WalkSlow .. TurnRun
    if (st >= 20 && st <= 25) return AU_GRP_JUMP;        // KneeBend .. JumpAerialB
    if (st == 31 || st == 32 || st == 59 || (st >= 214 && st <= 219)) return AU_GRP_LAND;
    if (st == 79 || st == 80) return AU_GRP_ATTACK;      // DownAttackD, DownAttackU
    if ((st >= 37 && st <= 57) || (st >= 67 && st <= 81) || (st >= 171 && st <= 188)) return AU_GRP_DAMAGE;   // the damage, downs, captures
    if (st >= 92 && st <= 95) return AU_GRP_ATTACK;      // CliffAttackQuick1 .. CliffAttackSlow2
    if (st >= 84 && st <= 99) return AU_GRP_LEDGE;       // CliffCatch .. CliffEscapeSlow2
    if (st >= 100 && st <= 151) return AU_GRP_ITEM;      // the item statuses (LightGet .. the item swings and shots)
    if (st == 155) return AU_GRP_GUARD_HIT;              // GuardSetOff
    if (st >= 152 && st <= 154) return AU_GRP_GUARD;
    if (st == 156 || st == 157) return AU_GRP_DODGE;     // EscapeF, EscapeB
    if (st >= 158 && st <= 165) return AU_GRP_SHIELD_BREAK;
    if (st >= 166 && st <= 170) return AU_GRP_THROW;
    if (st == 189) return AU_GRP_TAUNT;                  // Appeal
    if (st >= 202 && st <= 208) return AU_GRP_SMASH;     // AttackS4Hi .. AttackLw4
    if (st >= 190 && st <= 213) return AU_GRP_ATTACK;
    return AU_GRP_NONE;
}

// ref: ssb64 src/ft/ftmain.c:dFTMainHitCollisionFGMs [fgm_kind][fgm_level] (as ssb64_sound.c's kHitFGM): punch, kick, coin, burn,
// shock, slash, fan, bat
static const u16 kLabelHitFGM[8][3] = {
    { 40, 38, 37 }, { 34, 32, 31 }, { 216, 216, 216 }, { 28, 27, 25 },
    { 24, 23, 22 }, { 263, 262, 261 }, { 51, 51, 51 }, { 38, 37, 52 },
};

// A hit FGM's kind and level (the first row that has it; a kind whose three are one sound has no level)
static void ssb64_label_hit_of(u32 fgm, s32 *kind, s32 *level)
{
    *kind = *level = -1;
    for (s32 k = 0; k < 8; k++)
        for (s32 l = 0; l < 3; l++)
            if (kLabelHitFGM[k][l] == fgm) {
                *kind = k;
                *level = kLabelHitFGM[k][0] == kLabelHitFGM[k][2] ? -1 : l;
                return;
            }
}

static u8 ssb64_label_hit_element(s32 kind)
{
    switch (kind) {
    case 3: return AU_EL_FIRE;
    case 4: return AU_EL_ELECTRIC;
    case 5: return AU_EL_SLASH;
    default: return kind >= 0 ? AU_EL_PHYSICAL : AU_EL_NONE;
    }
}

// A hitbox's element (nGMHitElement: SSB64_ELEMENT_NORMAL, FIRE, ELECTRIC, SLASH, COIN, FREEZING, SLEEP), else its sound kind
// (Hitbox.game: kind << 4 | level)
static u8 ssb64_label_element(u32 el, u32 sound, u32 game)
{
    (void)sound;
    switch (el) {
    case 1: return AU_EL_FIRE;
    case 2: return AU_EL_ELECTRIC;
    case 3: return AU_EL_SLASH;
    case 5: return AU_EL_ICE;
    default: return ssb64_label_hit_element((s32)((game >> 4) & 0xF) < 8 ? (s32)((game >> 4) & 0xF) : 0);
    }
}

static const AuLabelMap kSsb64Labels = { "ssb64", SM_GAME_SSB64, ssb64_label_group, ssb64_label_element, ssb64_label_hit_element, -16.4F };

#define SYN_RATE 32000                        // the synth's output rate (dSYAudioPublicSettings)
#define FGM_TICK (AU_RATE * 184 / SYN_RATE)   // func_800293A8's period: 184 samples at 32 kHz = 276 frames
#define MAX_PLAYERS 24                        // sndplayers_num
#define MAX_VOICES 24                         // unk32: the FGM voices (ALWhatever8009EE0C)
#define MAX_LFOS 48                           // unk31
#define MAX_PVOICES 16                        // pvoices_num_max: the synth's physical voices
#define MAX_STOPS 64
#define MAX_SOUNDS 512
#define NONE 0xFF
#define DEFAULT_PRIO 50                       // unk_alsound_0x4C (dSYAudioPublicSettings.unk12)
#define MAX_RATIO 1.99996F                    // the resampler's limit (n_resample.c)
// Ours, not the game's: the FGM scripts drive the synth near full scale (a KO's blast with a voice
// and a hit sound reaches RMS 0.37 and saturates), which the N64 leaves to the TV's volume. Trimmed
// by about 4.4 dB so SSB64 sits near the other games' mixes and clear of the mixer's limiter.
#define MIX_TRIM 0.6F

// The ROM's sound files (smashbrothers.us.yaml; research/survey/audio.md §2 SSB64).
enum { F_CTL, F_TBL, F_UNK, F_FTBL, F_UCD, F_COUNT };
static const struct { const char *name; u32 off, size; } kFiles[F_COUNT] = {
    { "B1_sounds2.ctl", 0xC6B650u, 64416u }, { "B1_sounds2.tbl", 0xC7B1F0u, 2998752u },
    { "fgm.unk", 0xF573D0u, 2080u },         { "fgm.tbl", 0xF57BF0u, 11728u },
    { "fgm.ucd", 0xF5A9C0u, 19232u },
};

typedef struct Wave {             // an ALSound's ALWaveTable
    u32 base, len;                // in the .tbl
    u32 loop_start, loop_end;
    bool loop;
    u32 book;                     // the ALADPCMBook's offset in the .ctl
} Wave;

typedef struct Lfo {              // ALWhatever8009EDD0_siz24: one modulator of a voice
    u8 next, id, shape, target, post;
    f32 period, amp, offset, phase, x18, x1C, x20;
} Lfo;

typedef struct Voice {            // ALWhatever8009EE0C: an articulation (fgm.tbl) on a synth voice
    u8 next, lfos;                // the active list's link; the head of its LFOs (sorted by id)
    u8 state;                     // unk2A: 0 to free, 1 playing, 2 key-off, 3 start
    u8 prio;                      // unk2B
    u32 pc, mark;                 // unk20, unk24 (offsets into fgm.tbl)
    u16 timer;                    // unk28
    s16 pitch, note, pitch_prev;  // unk2C (the articulation's cents), unk30 (the note's), unk2E
    u8 vol, pan, fx;              // unk32, unk34, unk36
    u8 pvol, ppan, pfx;           // unk38, unk3A, unk3C (the player's)
    u8 vol_prev, pan_prev, pvol_prev, ppan_prev;
    u16 wave;                     // unk40 (a sound of the bank)
    u32 handle;                   // the mixer's voice, 0 none
    // ours
    s32 owner;
    u8 bus, ducked;
    AuCause why;                  // what started it (au_label.h): its player's
} Voice;

typedef struct Player {           // ALWhatever8009EDD0_siz34: one fgm.ucd script
    u8 next, parent;              // the active list's link; the player it forked from (0x4)
    u8 voice;                     // 0x28 (NONE)
    u8 staccato, release;         // 0x20, 0x21
    u8 prio;                      // 0x1F
    u8 vol, pan, fx, group;       // 0x22, 0x23, 0x2C, 0x2D
    u8 cvol, cpan, cfx;           // 0x2E, 0x2F, 0x30 (the caller's; 0x80: none)
    u32 pc, mark;                 // 0x8, 0xC (offsets into fgm.ucd)
    u16 timer;                    // 0x10 (0xFFFF: done, freed at the tick's end)
    u16 dur[6];                   // 0x12
    u16 art;                      // 0x24
    u32 serial;                   // 0x26, never reused (a handle names a player by it)
    // ours: who started it
    u32 cause;                    // the fx instance (FxInst.user)
    s32 owner;
    u8 bus, ducked;
    AuCause why;                  // what started it (au_label.h)
    u64 key_tick;
    u32 key_seq;
} Player;

typedef struct Ref { u8 idx; u32 serial; } Ref;

typedef struct Stop {             // a stop event and the players it holds ducked
    u8 active, n;
    u32 cause;
    Ref p[SSB64_SLOT_COUNT];
} Stop;

struct Ssb64Audio {
    AuMixer *mix;
    u8 *file[F_COUNT];
    u32 size[F_COUNT];
    // the bank
    Wave wave[MAX_SOUNDS];
    u32 nsounds, bank_rate, nloops;
    AuPcm pcm[MAX_SOUNDS];
    s16 *pcm_data[MAX_SOUNDS];
    u8 pcm_state[MAX_SOUNDS];     // 0 not tried, 1 ok, 2 absent
    // the FGM tables (count, then u32 offsets from the file's start)
    u32 nscripts, narts, nlfos;
    // the player
    Player pl[MAX_PLAYERS];
    Voice vo[MAX_VOICES];
    Lfo lfo[MAX_LFOS];
    u8 pl_head, pl_free, vo_head, vo_free, lfo_free;
    u32 serial, rand1, rand2;     // sRandomSeed2, sRandomSeed1
    // handles: the player each (entity, slot) names
    Ref slot[AU_MAX_ENTITIES][SSB64_SLOT_COUNT];
    Stop stop[MAX_STOPS];
    u32 next_cause, refused;
    Ssb64Music *music;            // the BGM player (ssb64_audio_music.c)
    s32 stage_bgm;                // the stage's track we started (-1: none, the items' music then plays nothing either)
};

// --- data -------------------------------------------------------------------------------------------

static u32 rd32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static f32 rdf(const u8 *p)
{
    u32 u = rd32(p);
    f32 f;
    memcpy(&f, &u, 4);
    return f;
}

static bool build_file(void *user, SmWriter *out, char *err, size_t errlen)
{
    u32 k = (u32)(uintptr_t)user;
    u8 *b = malloc(kFiles[k].size);
    sm_lock(SM_GAME_SSB64);   // (an importer thread may be reading the ROM too: sm_lock.h)
    bool ok = b && ssb64_rom_read(kFiles[k].off, kFiles[k].size, b);
    sm_unlock(SM_GAME_SSB64);
    if (!ok) {
        free(b);
        snprintf(err, errlen, "%s not in the ROM (yet)", kFiles[k].name);
        return false;
    }
    sm_put_bytes(out, b, kFiles[k].size);
    free(b);
    return true;
}

// A ROM file through the import cache (<root>/ssb64/sound/): the bytes as the ROM has them.
static u8 *load(u32 k, u32 *size)
{
    SmCacheKey key = { "ssb64", "sound", kFiles[k].name, ssb64_rom_source(), 1 };
    u8 *b = NULL;
    size_t n = 0;
    char err[128];
    if (!sm_cache_get_or_build(&key, build_file, (void *)(uintptr_t)k, &b, &n, NULL, err, sizeof err)) return NULL;
    if (n != kFiles[k].size) {
        free(b);
        return NULL;
    }
    *size = (u32)n;
    return b;
}

// A count + offsets table (fgm.ucd, fgm.tbl): its entry i's offset, 0 if out of range.
static u32 table_count(const Ssb64Audio *a, u32 f)
{
    u32 n = a->size[f] >= 4 ? rd32(a->file[f]) : 0;
    return 4 + 4 * (u64)n <= a->size[f] ? n : 0;
}

static u32 table_entry(const Ssb64Audio *a, u32 f, u32 i)
{
    u32 o = rd32(a->file[f] + 4 + 4 * i);
    return o < a->size[f] ? o : 0;
}

// ALBankFile -> bank[0] -> instArray[0] -> soundArray: each ALSound's wavetable (decode_ctl.py
// layout; the offsets are the .ctl's own until syAudioBnkfPatch* relocates them).
static bool parse_bank(Ssb64Audio *a)
{
    const u8 *c = a->file[F_CTL];
    u32 n = a->size[F_CTL];
#define OK(o, len) ((u64)(o) + (len) <= n)
    if (!OK(0, 8)) return false;
    u32 bank = rd32(c + 4);
    if (!OK(bank, 16)) return false;
    a->bank_rate = rd32(c + bank + 4);
    u32 inst = rd32(c + bank + 12);
    if (!OK(inst, 16)) return false;
    u32 count = (u32)((u16)(c[inst + 14] << 8 | c[inst + 15]));
    if (count > MAX_SOUNDS || !OK(inst + 16, 4 * count)) return false;
    for (u32 i = 0; i < count; i++) {
        u32 s = rd32(c + inst + 16 + 4 * i);
        if (!OK(s, 16)) return false;
        u32 wt = rd32(c + s + 8);
        if (!OK(wt, 20)) return false;
        Wave *w = &a->wave[i];
        w->base = rd32(c + wt);
        w->len = rd32(c + wt + 4);
        u32 type = c[wt + 8], loop = rd32(c + wt + 12);
        w->book = rd32(c + wt + 16);
        if (type != 0 || !w->book || !OK(w->book, 8)) w->len = 0;   // only VADPCM waves (all 322 are)
        if (loop && OK(loop, 12)) {
            w->loop_start = rd32(c + loop);
            w->loop_end = rd32(c + loop + 4);
            w->loop = w->loop_end > w->loop_start;   // (every loop here repeats forever: count -1)
            a->nloops += w->loop;
        }
    }
#undef OK
    a->nsounds = count;
    return true;
}

// Sound i's wave, VADPCM decoded on first use: the whole frames, or up to the loop's end.
const AuPcm *ssb64_audio_wave(Ssb64Audio *a, s32 i)
{
    if (!a || i < 0 || (u32)i >= a->nsounds) return NULL;
    if (a->pcm_state[i]) return a->pcm_state[i] == 1 ? &a->pcm[i] : NULL;
    a->pcm_state[i] = 2;
    const Wave *w = &a->wave[i];
    if (!w->len || (u64)w->base + w->len > a->size[F_TBL]) return NULL;
    AuVadpcmBook book;
    if (!au_vadpcm_book_read(&book, a->file[F_CTL] + w->book, a->size[F_CTL] - w->book)) return NULL;
    u32 frames = w->len / AU_VADPCM_FRAME_BYTES * AU_VADPCM_FRAME_SAMPLES;
    if (!frames) return NULL;
    s16 *pcm = malloc(sizeof(s16) * frames);
    s16 hist[AU_VADPCM_MAX_ORDER] = { 0 };
    frames = au_vadpcm_decode(&book, a->file[F_TBL] + w->base, w->len, hist, pcm, frames);
    bool loop = w->loop && w->loop_end <= frames && w->loop_start < w->loop_end;
    if (loop) frames = w->loop_end;   // ref: the synth jumps back at the loop's end (n_alAdpcmPull)
    a->pcm_data[i] = pcm;
    a->pcm[i] = (AuPcm){ pcm, frames, SYN_RATE, 1, loop, loop ? w->loop_start : 0 };
    a->pcm_state[i] = 1;
    return &a->pcm[i];
}

// --- script bytes -------------------------------------------------------------------------------------

// A byte of file f at *pc, or `end` past the file (the script then ends).
static u8 byte_at(const Ssb64Audio *a, u32 f, u32 *pc, u8 end)
{
    if (*pc >= a->size[f]) return end;
    return a->file[f][(*pc)++];
}

// The scripts' varint: one byte, or two when the first has bit 7 ((first & 0x7F) << 8 | second).
static u16 varint(const Ssb64Audio *a, u32 f, u32 *pc)
{
    u16 v = byte_at(a, f, pc, 0);
    if (v & 0x80) v = (u16)(((v & 0x7F) << 8) + byte_at(a, f, pc, 0));
    return v;
}

// --- the synth side: mixer voices ----------------------------------------------------------------------

static f32 cents_ratio(s32 c)   // alCents2Ratio, capped as the resampler caps it
{
    f32 r = powf(2.0F, (f32)c / 1200.0F);
    return r > MAX_RATIO ? MAX_RATIO : r;
}

static f32 voice_level(const Voice *v)   // (unk32 * unk38 * unk_alsound_0x5A) >> 7, of 32767
{
    return (f32)(((s32)v->vol * (s32)v->pvol * 127) >> 7) / 32767.0F * MIX_TRIM;
}

static f32 voice_pan(const Voice *v)
{
    s32 p = (s32)v->pan + (s32)v->ppan - 64;
    p = p < 0 ? 0 : p > 127 ? 127 : p;
    return (f32)p / 127.0F;   // the synth's 0 (left) .. 127 (right), equal power
}

static void mix_kill(Ssb64Audio *a, Voice *v, bool fade)
{
    if (!v->handle) return;
    if (fade) au_voice_cancel(a->mix, v->handle);
    else {
        AuVoice *m = au_voice_get(a->mix, v->handle);
        if (m) m->active = 0;
    }
    v->handle = 0;
}

// n_alSynAllocVoice: one of the 16 physical voices; when all are busy, a key-off's first, else the
// lowest priority at or below this one's gives way (_allocatePVoice).
static bool pvoice_free(Ssb64Audio *a, u8 prio)
{
    u32 used = 0;
    s32 lame = -1, low = -1;
    for (u8 i = a->vo_head; i != NONE; i = a->vo[i].next) {
        Voice *v = &a->vo[i];
        AuVoice *m = v->handle ? au_voice_get(a->mix, v->handle) : NULL;
        if (!m) {
            v->handle = 0;
            continue;
        }
        used++;
        if (m->releasing) lame = i;
        else if ((v->prio & 0x7F) <= (prio & 0x7F) && (low < 0 || (v->prio & 0x7F) <= (a->vo[low].prio & 0x7F))) low = i;
    }
    if (used < MAX_PVOICES) return true;
    s32 k = lame >= 0 ? lame : low;
    if (k < 0) return false;
    mix_kill(a, &a->vo[k], true);   // its FGM voice plays on, unheard (vvoice->pvoice = 0)
    return true;
}

static void voice_start(Ssb64Audio *a, Voice *v)
{
    mix_kill(a, v, true);
    const AuPcm *p = ssb64_audio_wave(a, v->wave);
    if (!p || !pvoice_free(a, v->prio)) return;
    AuVoiceDesc d = { p, voice_level(v), voice_pan(v), cents_ratio(v->pitch + v->note), (AuBus)v->bus, (u8)(v->prio & 0x7F),
                      v->owner, 0.0F, (u32)(v - a->vo), 0, 0 };
    au_label_apply(&d, &v->why, NULL);
    v->handle = au_voice_start(a->mix, &d);
    for (u8 k = 0; v->handle && k < v->ducked; k++) au_voice_duck(a->mix, v->handle, true);
}

// --- LFOs (the voice's modulators) ------------------------------------------------------------------

static f32 rand_1(Ssb64Audio *a)   // randFloat1
{
    a->rand1 = a->rand1 * 0x343FDu + 0x269EC3u;
    return (f32)((a->rand1 >> 16) & 0xFFFF) / 65536.0F;
}

static f32 rand_2(Ssb64Audio *a)   // randFloat2
{
    a->rand2 = a->rand2 * 0x343FDu + 0x269EC3u;
    return (f32)((a->rand2 >> 16) & 0xFFFF) / 65536.0F;
}

// Articulation op 0x40: LFO `idx` of fgm.unk as the voice's modulator `id` (replacing one with that
// id, else inserted in id order).
static void lfo_add(Ssb64Audio *a, Voice *v, u8 id, u16 idx)
{
    const u8 *e = a->file[F_UNK] + 4 + 16 * (u32)idx;
    u8 prev = NONE, cur = v->lfos, node = NONE;
    for (;;) {
        if (cur == NONE || id < a->lfo[cur].id) {
            node = a->lfo_free;
            if (node == NONE) return;
            a->lfo_free = a->lfo[node].next;
            a->lfo[node].next = cur;
            if (prev != NONE) a->lfo[prev].next = node;
            else v->lfos = node;
            break;
        }
        if (a->lfo[cur].id == id) {
            node = cur;
            break;
        }
        prev = cur;
        cur = a->lfo[cur].next;
    }
    Lfo *l = &a->lfo[node];
    f32 phase = (f32)e[3];
    l->id = id;
    l->shape = e[0];
    l->target = e[1];
    l->post = e[2];
    l->period = rdf(e + 4);
    l->amp = rdf(e + 8);
    l->offset = rdf(e + 12);
    l->phase = l->period * phase * (1.0F / 256.0F);
    switch (l->shape) {
    case 4: case 8: {
        f32 (*rnd)(Ssb64Audio *) = l->shape == 4 ? rand_1 : rand_2;
        l->x20 = rnd(a) * l->amp + l->offset;
        l->x18 = rnd(a) * l->period;
        l->phase = l->x18 * phase * (1.0F / 256.0F);
        break;
    }
    case 5:
        l->x1C = 0.0F;
        l->x20 = rand_1(a) * l->amp + l->offset;
        l->x18 = rand_1(a) * l->period + 0.5F;
        l->phase = l->x18 * phase * (1.0F / 256.0F);
        break;
    default: break;
    }
}

static void lfo_remove(Ssb64Audio *a, Voice *v, u8 id)   // op 0x50
{
    for (u8 prev = NONE, cur = v->lfos; cur != NONE; prev = cur, cur = a->lfo[cur].next) {
        if (a->lfo[cur].id != id) continue;
        if (prev == NONE) v->lfos = a->lfo[cur].next;
        else a->lfo[prev].next = a->lfo[cur].next;
        a->lfo[cur].next = a->lfo_free;
        a->lfo_free = cur;
        return;
    }
}

static f32 clampf(f32 x, f32 lo, f32 hi) { return x < lo ? lo : x > hi ? hi : x; }

// One tick of the voice's LFOs, each written to its target (func_80027460's second half).
static void lfo_run(Ssb64Audio *a, Voice *v)
{
    f32 scratch[10] = { 0 };
    for (u8 i = v->lfos; i != NONE; i = a->lfo[i].next) {
        Lfo *l = &a->lfo[i];
        f32 out;
        if (l->shape < 4) {
            l->phase += 1.0F;
            if (l->period < l->phase) l->phase -= l->period;
        }
        switch (l->shape) {
        case 0: {   // sine (gSYSinTable: a half wave in 2048 steps, the sign from bit 11)
            s32 k = (s32)((l->phase / l->period) * 4096.0F) & 0xFFF;
            f32 s = sinf(3.14159265F * (f32)(k & 0x7FF) / 2048.0F);
            out = ((k & 0x800) ? -s : s) * l->amp + l->offset;
            break;
        }
        case 1: out = (l->period / 2.0F < l->phase) ? l->amp : l->offset; break;   // square
        case 2: out = l->amp * l->phase / l->period + l->offset; break;          // saw up
        case 3: out = l->amp * (l->period - l->phase) / l->period + l->offset; break;
        case 4: case 8: {   // sample and hold
            f32 (*rnd)(Ssb64Audio *) = l->shape == 4 ? rand_1 : rand_2;
            l->phase += 1.0F;
            if (l->x18 < l->phase) {
                l->x20 = rnd(a) * l->amp + l->offset;
                l->x18 = rnd(a) * l->period;
                l->phase = 0.0F;
            }
            out = l->x20;
            break;
        }
        case 5:     // random, interpolated
            l->phase += 1.0F;
            if (l->x18 < l->phase) {
                l->x1C = l->x20;
                l->x20 = rand_1(a) * l->amp + l->offset;
                l->x18 = rand_1(a) * l->period + 0.5F;
                l->phase = 0.0F;
            }
            out = (l->x20 - l->x1C) * l->phase / l->x18 + l->x1C;
            break;
        case 6: case 7:   // one-shot ramps
            l->phase += 1.0F;
            if (l->period < l->phase) l->phase = l->period;
            out = l->amp * (l->shape == 6 ? l->phase : l->period - l->phase) / l->period + l->offset;
            break;
        default: out = 0.0F; break;
        }
        if ((l->post >> 4) == 1) out += scratch[(l->post & 0xF) % 10];
        else if ((l->post >> 4) == 2) out *= scratch[(l->post & 0xF) % 10];
        if (!isfinite(out)) out = 0.0F;   // (a zero period in the table: nothing sane to send)
        u8 t = l->target;
        switch (t) {
        case 11: out += (f32)v->vol; /* fallthrough */
        case 10: v->vol = (u8)clampf(out, 0.0F, 127.0F); break;
        case 13: out += (f32)v->pitch; /* fallthrough */
        case 12: v->pitch = (s16)clampf(out, -1200.0F, 1200.0F); break;
        case 15: out += (f32)v->pan; /* fallthrough */
        case 14: v->pan = (u8)clampf(out, 0.0F, 127.0F); break;
        default: {
            if (t < 10) {
                scratch[t] = out;
                break;
            }
            Lfo *o = l;
            u32 param = t;
            if (t >= 24) {   // another modulator of the voice: (target - 24) / 8 is its id
                u8 want = (u8)((t - 24) / 8), j = v->lfos;
                while (j != NONE && a->lfo[j].id != want) j = a->lfo[j].next;
                if (j == NONE) break;
                o = &a->lfo[j];
                param = (t - 24) % 8 + 16;
            }
            switch (param) {
            case 17: out += o->period; /* fallthrough */
            case 16: o->period = out; break;
            case 19: out += o->amp; /* fallthrough */
            case 18: o->amp = out; break;
            case 21: out += o->offset; /* fallthrough */
            case 20: o->offset = out; break;
            case 23: out += o->phase; /* fallthrough */
            case 22: o->phase = out; break;
            default: break;
            }
            break;
        }
        }
    }
}

// --- voices: func_80027460 ------------------------------------------------------------------------

static u8 rel7(u8 cur, u8 arg)   // the articulation's set (<= 127) or relative (- 192) byte
{
    if (arg <= 127) return arg;
    s32 v = (s32)arg - 192 + cur;
    return (u8)(v < 0 ? 0 : v > 127 ? 127 : v);
}

static void voice_off(Ssb64Audio *a, u8 vi)   // func_8002668C: the articulation stops, key-off
{
    if (vi == NONE) return;
    a->vo[vi].timer = 0;
    a->vo[vi].state = 2;
}

static void voice_articulate(Ssb64Audio *a, Voice *v)
{
    u32 pc = v->pc;
    u16 timer = 0;
    for (u32 guard = 0; guard < 1024; guard++) {
        u8 in = byte_at(a, F_FTBL, &pc, 0x70);
        timer = in & 0xF;
        if (timer & 0x8) {
            u8 p2 = byte_at(a, F_FTBL, &pc, 0);
            timer = (u16)(((timer & 0x7) << 7) + (p2 & 0x7F));
            if (p2 & 0x80) timer = (u16)((timer << 8) + byte_at(a, F_FTBL, &pc, 0));
        }
        switch (in & 0xF0) {
        case 0x00: v->vol = rel7(v->vol, byte_at(a, F_FTBL, &pc, 0)); break;
        case 0x10: v->pan = rel7(v->pan, byte_at(a, F_FTBL, &pc, 0)); break;
        case 0x20: {   // cents: absolute within +-1200, else relative (- 2400)
            u16 hi = byte_at(a, F_FTBL, &pc, 0);
            s16 p = (s16)(u16)((hi << 8) | byte_at(a, F_FTBL, &pc, 0));
            if (p <= 0x4B0) v->pitch = p < -0x4B0 ? -0x4B0 : p;
            else {
                s32 q = p - 0x960 + v->pitch;
                v->pitch = (s16)(q < -0x4B0 ? -0x4B0 : q > 0x4B0 ? 0x4B0 : q);
            }
            break;
        }
        case 0x30: v->fx = rel7(v->fx, byte_at(a, F_FTBL, &pc, 0)); break;
        case 0x40: {
            u8 id = byte_at(a, F_FTBL, &pc, 0);
            u16 idx = varint(a, F_FTBL, &pc);
            if (idx < a->nlfos) lfo_add(a, v, id, idx);
            break;
        }
        case 0x50: lfo_remove(a, v, byte_at(a, F_FTBL, &pc, 0)); break;
        case 0x60: {   // the wave: sound idx of the bank's instrument, started this tick
            u16 idx = varint(a, F_FTBL, &pc);
            if (idx < a->nsounds) {
                v->wave = idx;
                v->state = 3;
            }
            break;
        }
        case 0x70: v->state = 2; timer = 10000; break;
        case 0x80: v->mark = pc; break;
        case 0x90: pc = v->mark; break;
        default: break;
        }
        if (timer) break;
    }
    v->pc = pc;
    v->timer = timer ? timer : 10000;
}

static void voice_step(Ssb64Audio *a, Voice *v)
{
    if (v->timer && --v->timer == 0) voice_articulate(a, v);
    lfo_run(a, v);
    switch (v->state) {
    case 1: {
        AuVoice *m = v->handle ? au_voice_get(a->mix, v->handle) : NULL;
        if (!m) break;
        if (v->pitch != v->pitch_prev) {
            m->pitch = cents_ratio(v->pitch + v->note);
            m->step = (f32)m->pcm->rate / (f32)AU_RATE * m->pitch;
        }
        if (v->vol != v->vol_prev || v->pvol != v->pvol_prev) m->vol = voice_level(v);
        if (v->pan != v->pan_prev || v->ppan != v->ppan_prev) m->pan = voice_pan(v);
        break;
    }
    case 2:   // n_alSynSetVol(0, 5750 us): silent over one tick, then freed
        if (v->handle) au_voice_release(a->mix, v->handle, FGM_TICK);
        v->state = 0;
        break;
    case 3:
        voice_start(a, v);
        v->state = v->handle ? 1 : 0;
        break;
    default: break;
    }
    v->pitch_prev = v->pitch;
    v->vol_prev = v->vol;
    v->pan_prev = v->pan;
    v->pvol_prev = v->pvol;
    v->ppan_prev = v->ppan;
}

// func_80026B40 / func_80026A6C: a voice for articulation `art`, NULL (NONE) when all 24 are busy.
static u8 voice_new(Ssb64Audio *a, u16 art)
{
    if (art >= a->narts || a->vo_free == NONE) return NONE;
    u8 vi = a->vo_free;
    Voice *v = &a->vo[vi];
    a->vo_free = v->next;
    memset(v, 0, sizeof *v);
    v->next = a->vo_head;
    a->vo_head = vi;
    v->lfos = NONE;
    v->timer = 1;
    v->pc = v->mark = table_entry(a, F_FTBL, art);
    v->state = 3;
    v->vol = 0x7F;
    v->pan = 0x40;
    v->prio = DEFAULT_PRIO;
    v->pvol = 0xFF;
    v->ppan = 0x40;
    return vi;
}

// --- players: func_80026B90 ----------------------------------------------------------------------

static void player_kill_voice(Ssb64Audio *a, Player *p)
{
    if (p->voice == NONE) return;
    voice_off(a, p->voice);
    p->voice = NONE;
}

static u8 player_alloc(Ssb64Audio *a)
{
    u8 i = a->pl_free;
    if (i != NONE) a->pl_free = a->pl[i].next;
    return i;
}

// D9: a copy of the player running script idx, appended to the list (it runs this same tick).
static void player_fork(Ssb64Audio *a, u8 pi, u16 idx)
{
    if (idx >= a->nscripts) return;
    u8 qi = player_alloc(a);
    if (qi == NONE) return;
    Player *q = &a->pl[qi];
    *q = a->pl[pi];
    q->next = NONE;
    u8 t = pi;
    while (a->pl[t].next != NONE) t = a->pl[t].next;
    a->pl[t].next = qi;
    q->timer = 1;
    q->pc = q->mark = table_entry(a, F_UCD, idx);
    q->serial = ++a->serial;
    q->voice = NONE;
    if (q->parent == NONE) q->parent = pi;
}

static void player_step(Ssb64Audio *a, u8 pi)
{
    Player *p = &a->pl[pi];
    if (p->timer == 0xFFFF || p->timer == 0 || --p->timer != 0) return;
    if (p->release) {   // a staccato note's early key-off, then the next step
        p->release = 0;
        player_kill_voice(a, p);
        p->timer = 1;
        return;
    }
    u32 pc = p->pc;
    u16 timer = 0;
    s16 t5 = 0;
    for (u32 guard = 0; guard < 1024; guard++) {
        u8 in = byte_at(a, F_UCD, &pc, 0xD0);
        if ((in & 0xF8) >= 0xD0) {
            timer = 0;
            switch (in) {
            case 0xD0: timer = 0xFFFF; player_kill_voice(a, p); break;
            case 0xD1: p->art = varint(a, F_UCD, &pc); break;
            case 0xD2: p->staccato = (byte_at(a, F_UCD, &pc, 0) & 0x80) != 0; break;
            case 0xD3: p->prio = byte_at(a, F_UCD, &pc, 0); break;   // the priority (the survey's correction)
            case 0xD4: for (int i = 0; i < 6; i++) p->dur[i] = varint(a, F_UCD, &pc); break;
            case 0xD5: p->vol = byte_at(a, F_UCD, &pc, 0); break;
            case 0xD6: {
                s32 v = (s8)byte_at(a, F_UCD, &pc, 0) + p->vol;
                p->vol = (u8)(v < 0 ? 0 : v > 0xFF ? 0xFF : v);
                break;
            }
            case 0xD7: p->pan = byte_at(a, F_UCD, &pc, 0); break;
            case 0xD8: {
                s32 v = (s8)byte_at(a, F_UCD, &pc, 0) + p->pan;
                p->pan = (u8)(v < 0 ? 0 : v > 0x7F ? 0x7F : v);
                break;
            }
            case 0xD9: {
                u16 idx = varint(a, F_UCD, &pc);
                p->pc = pc;   // (the copy's own position is set; ours carries on below)
                player_fork(a, pi, idx);
                p = &a->pl[pi];
                break;
            }
            case 0xDA: p->mark = pc; break;
            case 0xDB: pc = p->mark; break;
            case 0xDC: p->fx = byte_at(a, F_UCD, &pc, 0); break;
            case 0xDD: {
                s32 v = (s8)byte_at(a, F_UCD, &pc, 0) + p->fx;
                p->fx = (u8)(v < 0 ? 0 : v > 0x7F ? 0x7F : v);
                break;
            }
            case 0xDE:   // the exclusion group (the survey's correction): the lower priority stops
                p->group = byte_at(a, F_UCD, &pc, 0);
                if (!p->group) break;
                for (u8 qi = a->pl_head; qi != NONE; qi = a->pl[qi].next) {
                    Player *q = &a->pl[qi];
                    if (qi == pi || q->group != p->group) continue;
                    if ((p->prio & 0x7F) >= (q->prio & 0x7F)) {
                        q->timer = 0xFFFF;
                        player_kill_voice(a, q);
                    } else {
                        timer = 0xFFFF;
                        player_kill_voice(a, p);
                    }
                }
                break;
            case 0xDF: t5 = -0x960; break;
            case 0xE0: t5 = -0x12C0; break;
            default: break;
            }
        } else {
            timer = in & 7;
            if (timer >= 1 && timer <= 6) timer = p->dur[timer - 1];
            else if (timer == 7) timer = varint(a, F_UCD, &pc);
            if (!(in & 0xF8)) {   // a rest
                player_kill_voice(a, p);
            } else {
                s16 cents = (s16)((s32)(in >> 3) * 100 - 1300 + t5);
                if (p->voice != NONE) {   // legato: the voice takes the new note
                    Voice *v = &a->vo[p->voice];
                    v->note = cents;
                    t5 = 0;
                    v->pitch_prev = (s16)(v->pitch + 1);
                } else {
                    u8 vi = voice_new(a, p->art);
                    if (vi != NONE) {
                        Voice *v = &a->vo[vi];
                        v->prio = p->prio;
                        v->note = cents;
                        t5 = 0;
                        v->pvol = (u8)(((u32)p->vol * p->cvol) >> 7);
                        v->ppan = p->cpan != 0x80 ? p->cpan : p->pan;
                        v->pfx = p->cfx != 0x80 ? (u8)(p->cfx * 2) : p->fx;
                        v->owner = p->owner;
                        v->bus = p->bus;
                        v->why = p->why;
                        v->ducked = p->ducked;
                        p->voice = vi;
                    }
                }
                if (timer > 1 && p->staccato) {
                    timer--;
                    p->release = 1;
                }
            }
        }
        if (timer) break;
    }
    p->pc = pc;
    p->timer = timer ? timer : 0xFFFF;
}

// func_800293A8: the synth's client, every 184 samples of 32 kHz.
static void fgm_tick(void *user)
{
    Ssb64Audio *a = user;
    // the voices keyed off last tick are done (n_alSynStopVoice / FreeVoice)
    for (u8 prev = NONE, vi = a->vo_head; vi != NONE;) {
        Voice *v = &a->vo[vi];
        u8 next = v->next;
        if (v->state == 0) {
            if (v->handle) {
                AuVoice *m = au_voice_get(a->mix, v->handle);
                if (m && !m->releasing) au_voice_cancel(a->mix, v->handle);
                v->handle = 0;
            }
            for (u8 pi = a->pl_head; pi != NONE; pi = a->pl[pi].next)
                if (a->pl[pi].voice == vi) a->pl[pi].voice = NONE;
            if (v->lfos != NONE) {
                u8 last = v->lfos;
                while (a->lfo[last].next != NONE) last = a->lfo[last].next;
                a->lfo[last].next = a->lfo_free;
                a->lfo_free = v->lfos;
                v->lfos = NONE;
            }
            if (prev != NONE) a->vo[prev].next = next;
            else a->vo_head = next;
            v->next = a->vo_free;
            a->vo_free = vi;
        } else {
            prev = vi;
        }
        vi = next;
    }
    for (u8 pi = a->pl_head; pi != NONE; pi = a->pl[pi].next) player_step(a, pi);
    for (u8 vi = a->vo_head; vi != NONE; vi = a->vo[vi].next) voice_step(a, &a->vo[vi]);
    for (u8 prev = NONE, pi = a->pl_head; pi != NONE;) {
        u8 next = a->pl[pi].next;
        if (a->pl[pi].timer == 0xFFFF) {
            if (prev != NONE) a->pl[prev].next = next;
            else a->pl_head = next;
            a->pl[pi].next = a->pl_free;
            a->pl[pi].timer = 0;
            a->pl[pi].serial = 0;
            a->pl_free = pi;
        } else {
            prev = pi;
        }
        pi = next;
    }
    rand_2(a);
}

// func_80026738: the player and the players it forked stop (their voices key off).
static void player_stop(Ssb64Audio *a, u8 target, bool cancel)
{
    for (u8 prev = NONE, pi = a->pl_head; pi != NONE;) {
        Player *p = &a->pl[pi];
        u8 next = p->next;
        if (pi == target || p->parent == target) {
            if (p->voice != NONE) {
                Voice *v = &a->vo[p->voice];
                if (cancel) {   // a misprediction: 2 ms out, the voice freed next tick
                    mix_kill(a, v, true);
                    v->state = 0;
                } else {
                    for (; v->ducked; v->ducked--) au_voice_duck(a->mix, v->handle, false);
                    voice_off(a, p->voice);
                }
            }
            if (prev != NONE) a->pl[prev].next = next;
            else a->pl_head = next;
            p->next = a->pl_free;
            p->timer = 0;
            p->serial = 0;
            a->pl_free = pi;
        } else {
            prev = pi;
        }
        pi = next;
    }
}

// A predicted stop holds the player (and its forks) silent in place; a cancelled one lets it go.
static void player_duck(Ssb64Audio *a, u8 target, bool on)
{
    for (u8 pi = a->pl_head; pi != NONE; pi = a->pl[pi].next) {
        Player *p = &a->pl[pi];
        if (pi != target && p->parent != target) continue;
        if (!on && !p->ducked) continue;
        p->ducked = (u8)(p->ducked + (on ? 1 : -1));
        if (p->voice == NONE) continue;
        Voice *v = &a->vo[p->voice];
        if (!on && !v->ducked) continue;
        v->ducked = (u8)(v->ducked + (on ? 1 : -1));
        if (v->handle) au_voice_duck(a->mix, v->handle, on);
    }
}

static bool ref_live(const Ssb64Audio *a, Ref r)
{
    return r.idx != NONE && r.idx < MAX_PLAYERS && r.serial && a->pl[r.idx].serial == r.serial;
}

// --- the fx hooks ------------------------------------------------------------------------------------

static bool want(void *self, const SimEvent *ev)
{
    (void)self;
    return ev->game == SM_GAME_SSB64 && (ev->kind == SSB64_EV_SFX || ev->kind == SSB64_EV_SFX_STOP || ev->kind == SM_EV_NARRATE ||
                                         ev->kind == SSB64_EV_BGM);
}

// The announcer's FGM for a call (sm_start.h SmCall), -1 none (US values of gm/gmsound.h's nSYAudioFGMVoice*).
// ref: ssb64 src/if/ifcommon.c:ifCommonCountdownThread (Three, Two, One, Go), ifCommonAnnounce*
s32 ssb64_audio_call_fgm(s32 call)
{
    switch (call) {
    case SM_CALL_3: return 470;
    case SM_CALL_2: return 469;
    case SM_CALL_1: return 467;
    case SM_CALL_GO: return 490;
    case SM_CALL_GAME: return 488;
    case SM_CALL_TIME: return 527;
    case SM_CALL_SUDDEN_DEATH: return 514;
    case SM_CALL_NO_CONTEST: return 502;
    case SM_CALL_WINNER_IS: return 534;
    case SM_CALL_WINS: return 533;   // (the results say it after a team: "Red Team... wins!")
    default: return -1;   // (no "Ready" in SSB64; SM_CALL_NAME: ssb64_audio_name_fgm)
    }
}

// The announcer's FGM naming a fighter kind (nFTKind; US values of gm/gmsound.h's nSYAudioVoiceAnnounce*), -1 none.
// The twelve: the results' "This game's winner is... <name>!"; Metal Mario, the polygons ("Fighting Polygon Team")
// and Giant Donkey Kong: the 1P game's opponent intros. Master Hand has no name call.
// ref: ssb64 src/mn/mnvsmode/mnvsresults.c:mnVSResultsAnnounceWinner (announce_names),
//      src/sc/sc1pmode/sc1pintro.c:sc1PIntroUpdateAnnounce (vs_fighter_voices)
s32 ssb64_audio_name_fgm(s32 kind)
{
    // Mario, Fox, Donkey, Samus, Luigi, Link, Yoshi, Captain, Kirby, Pikachu, Purin, Ness
    static const s16 kNames[12] = { 499, 486, 483, 513, 498, 497, 535, 485, 496, 507, 508, 501 };
    if (kind >= 0 && kind < 12) return kNames[kind];
    if (kind == 13) return 462;              // nFTKindMMario: Metal Mario
    if (kind >= 14 && kind <= 25) return 482; // nFTKindNMario..NNess: Fighting Polygon Team
    if (kind == 26) return 489;              // nFTKindGDonkey: Giant Donkey Kong
    return -1;
}

// The FGM an SM_EV_NARRATE plays (its args: the call, and for SM_CALL_NAME the fighter's SmGame and kind), -1 none.
static s32 narrate_fgm(const SimEvent *ev)
{
    if (ev->args[0] == SM_CALL_NAME) return ev->nargs >= 3 && ev->args[1] == SM_GAME_SSB64 ? ssb64_audio_name_fgm((s32)ev->args[2]) : -1;
    return ssb64_audio_call_fgm((s32)ev->args[0]);
}

static void play_fgm(Ssb64Audio *a, FxInst *fi, u32 id, u32 slot, u32 flags, u32 balance);

// func_800269C0 (and lbCommonMakePositionFGM with a balance): a player on script id, NULL (NONE)
// when the id isn't a script or the 24 players are busy.
static void spawn_sfx(Ssb64Audio *a, FxInst *fi)
{
    const u32 *arg = fi->ev.args;
    if (fi->ev.kind == SM_EV_NARRATE) {   // the announcer (ifCommonAnnounce*: func_800269C0, no handle)
        s32 id = narrate_fgm(&fi->ev);
        fi->user = ++a->next_cause;
        if (id >= 0) play_fgm(a, fi, (u32)id, SSB64_SLOT_NONE, SSB64_SFX_F_VOICE, SSB64_BALANCE_NONE);
        return;
    }
    fi->user = ++a->next_cause;
    play_fgm(a, fi, arg[SSB64_SFX_ID], arg[SSB64_SFX_SLOT], arg[SSB64_SFX_FLAGS], arg[SSB64_SFX_BALANCE]);
}

static void play_fgm(Ssb64Audio *a, FxInst *fi, u32 id, u32 slot, u32 flags, u32 balance)
{
    if (id >= a->nscripts) return;
    u8 pi = player_alloc(a);
    if (pi == NONE) {
        a->refused++;
        return;
    }
    Player *p = &a->pl[pi];
    memset(p, 0, sizeof *p);
    p->next = a->pl_head;
    a->pl_head = pi;
    p->parent = p->voice = NONE;
    p->timer = 1;
    p->pc = p->mark = table_entry(a, F_UCD, id);
    p->prio = DEFAULT_PRIO;
    for (int i = 0; i < 6; i++) p->dur[i] = (u16)(10 * (i + 1));
    p->vol = 0xFF;
    p->pan = p->fx = 0x40;
    p->cvol = 0x7F;
    p->cpan = balance <= 0x7F ? (u8)balance : 0x80;
    p->cfx = 0x80;
    p->serial = ++a->serial;
    p->cause = fi->user;
    p->owner = fi->ev.entity;
    p->bus = (flags & SSB64_SFX_F_VOICE) ? AU_BUS_VOICE : AU_BUS_SFX;
    if (flags & SSB64_SFX_F_HIT) {
        s32 kind, level;
        ssb64_label_hit_of(id, &kind, &level);
        au_cause_take(&p->why, &kSsb64Labels, &fi->ev, AU_HINT_HIT, id, level, 3, kind);
    } else {
        au_cause_take(&p->why, &kSsb64Labels, &fi->ev,
                      fi->ev.kind == SM_EV_NARRATE ? AU_LABEL_NARRATOR : (flags & SSB64_SFX_F_VOICE) ? AU_LABEL_VOICE : 0, id, -1, 0, -1);
    }
    p->key_tick = fi->tick;
    p->key_seq = fi->ev.seq;
    if (slot != SSB64_SLOT_NONE && slot < SSB64_SLOT_COUNT && fi->ev.entity >= 0 && fi->ev.entity < AU_MAX_ENTITIES)
        a->slot[fi->ev.entity][slot] = (Ref){ pi, p->serial };
}

static bool older(const Player *p, const FxInst *stop)
{
    return p->key_tick < stop->tick || (p->key_tick == stop->tick && p->key_seq < stop->ev.seq);
}

static void spawn_stop(Ssb64Audio *a, FxInst *fi)
{
    s32 e = fi->ev.entity;
    if (e < 0 || e >= AU_MAX_ENTITIES) return;
    Stop *st = NULL;
    for (u32 i = 0; i < MAX_STOPS && !st; i++)
        if (!a->stop[i].active) st = &a->stop[i];
    if (!st) return;
    memset(st, 0, sizeof *st);
    st->active = 1;
    st->cause = fi->user = ++a->next_cause;
    for (u32 s = 1; s < SSB64_SLOT_COUNT; s++) {
        Ref r = a->slot[e][s];
        if (!(fi->ev.args[0] & (1u << s)) || !ref_live(a, r) || !older(&a->pl[r.idx], fi)) continue;
        player_duck(a, r.idx, true);
        st->p[st->n++] = r;
    }
}

static Stop *stop_of(Ssb64Audio *a, u32 cause)
{
    for (u32 i = 0; i < MAX_STOPS; i++)
        if (a->stop[i].active && a->stop[i].cause == cause) return &a->stop[i];
    return NULL;
}

static void unbind(Ssb64Audio *a, u8 pi)
{
    for (u32 e = 0; e < AU_MAX_ENTITIES; e++)
        for (u32 s = 0; s < SSB64_SLOT_COUNT; s++)
            if (a->slot[e][s].idx == pi && a->slot[e][s].serial == a->pl[pi].serial) a->slot[e][s] = (Ref){ NONE, 0 };
}

static void spawn(void *self, FxInst *fi)
{
    Ssb64Audio *a = self;
    if (fi->ev.kind == SSB64_EV_SFX || fi->ev.kind == SM_EV_NARRATE) spawn_sfx(a, fi);
    else if (fi->ev.kind == SSB64_EV_SFX_STOP) spawn_stop(a, fi);
    else if (fi->ev.kind == SSB64_EV_BGM && a->stage_bgm >= 0) {   // the items' music (syAudioPlayBGM), or the stage's again
        s32 bgm = fi->ev.args[0] ? (s32)fi->ev.args[0] : a->stage_bgm;
        if (bgm != ssb64_audio_bgm(a)) ssb64_audio_play_bgm(a, bgm, 1.0F);
    }
}

static void cancel(void *self, FxInst *fi)
{
    Ssb64Audio *a = self;
    if (!fi->user) return;
    if (fi->ev.kind == SSB64_EV_SFX || fi->ev.kind == SM_EV_NARRATE) {   // a mispredicted sound: its players (and forks) go, 2 ms out
        for (u8 pi = a->pl_head; pi != NONE;) {
            u8 next = a->pl[pi].next;
            if (a->pl[pi].cause == fi->user) {
                unbind(a, pi);
                player_stop(a, pi, true);
                next = a->pl_head;   // (the list changed under us)
            }
            pi = next;
        }
    } else if (fi->ev.kind == SSB64_EV_SFX_STOP) {   // a mispredicted stop: its sounds come back
        Stop *st = stop_of(a, fi->user);
        if (!st) return;
        for (u32 k = 0; k < st->n; k++)
            if (ref_live(a, st->p[k])) player_duck(a, st->p[k].idx, false);
        st->active = 0;
    }
}

static void final(void *self, FxInst *fi)
{
    Ssb64Audio *a = self;
    if (fi->ev.kind != SSB64_EV_SFX_STOP || !fi->user) return;
    Stop *st = stop_of(a, fi->user);
    if (!st) return;
    for (u32 k = 0; k < st->n; k++) {
        if (!ref_live(a, st->p[k])) continue;
        u8 pi = st->p[k].idx;
        player_duck(a, pi, false);
        unbind(a, pi);
        player_stop(a, pi, false);
    }
    st->active = 0;
}

static void destroy(void *self) { ssb64_audio_destroy(self); }

static bool play_song(void *self, const char *song)
{
    s32 bgm = ssb64_bgm_by_name(song);
    return bgm >= 0 && ssb64_audio_play_bgm(self, bgm, 1.0F);
}

static bool music_source(void *self, AuMusicSource *out)
{
    Ssb64Audio *a = self;
    return ssb64_music_source(a->music, out);
}

AuGame ssb64_audio_game(Ssb64Audio *a)
{
    AuGame g = { a, want, spawn, cancel, final, destroy, music_source, play_song, NULL, NULL };
    return g;
}

// --- the music (ssb64_audio_music.c holds the player) ----------------------------------------------------

bool ssb64_audio_play_bgm(Ssb64Audio *a, s32 bgm, f32 level) { return a && ssb64_music_play(a->music, bgm, level); }
s32 ssb64_audio_bgm(const Ssb64Audio *a) { return a ? ssb64_music_id(a->music) : -1; }
bool ssb64_audio_bgm_stopped(const Ssb64Audio *a) { return a && ssb64_music_stopped(a->music); }

// --- setup ---------------------------------------------------------------------------------------------

Ssb64Audio *ssb64_audio_create(AuMixer *mix, const AuSetup *setup)
{
    Ssb64Audio *a = calloc(1, sizeof *a);
    a->mix = mix;
    a->music = ssb64_music_new(mix);   // (one bank serves every fighter and stage; the stage's music loads when it starts)
    bool ok = true;
    for (u32 k = 0; k < F_COUNT && ok; k++) ok = (a->file[k] = load(k, &a->size[k])) != NULL;
    if (ok) ok = parse_bank(a);
    if (ok) {
        a->nscripts = table_count(a, F_UCD);
        a->narts = table_count(a, F_FTBL);
        a->nlfos = a->size[F_UNK] >= 4 ? rd32(a->file[F_UNK]) : 0;
        if (4 + 16 * (u64)a->nlfos > a->size[F_UNK]) a->nlfos = 0;
        ok = a->nscripts && a->narts;
    }
    if (!ok) {
        fprintf(stderr, "ssb64 audio: the ROM's sound data can't be read; SSB64 plays silent\n");
        ssb64_audio_destroy(a);
        return NULL;
    }
    // the free lists (func_80026204)
    for (u32 i = 0; i < MAX_PLAYERS; i++) a->pl[i].next = i + 1 < MAX_PLAYERS ? (u8)(i + 1) : NONE;
    for (u32 i = 0; i < MAX_VOICES; i++) a->vo[i].next = i + 1 < MAX_VOICES ? (u8)(i + 1) : NONE;
    for (u32 i = 0; i < MAX_LFOS; i++) a->lfo[i].next = i + 1 < MAX_LFOS ? (u8)(i + 1) : NONE;
    a->pl_head = a->vo_head = NONE;
    a->pl_free = a->vo_free = a->lfo_free = 0;
    memset(a->slot, NONE, sizeof a->slot);
    for (u32 e = 0; e < AU_MAX_ENTITIES; e++)
        for (u32 s = 0; s < SSB64_SLOT_COUNT; s++) a->slot[e][s].serial = 0;
    a->rand1 = 1;   // sRandomSeed2 = 1 (func_80026204)
    au_mix_add_ticker(mix, FGM_TICK, fgm_tick, a);
    a->stage_bgm = -1;
    if (setup && setup->music) {   // the stage's own theme, or the track picked for it
        s32 bgm = ssb64_bgm_by_name(setup->song);
        if (bgm < 0) bgm = ssb64_bgm_for_stage(setup->stage);
        if (bgm >= 0 && ssb64_audio_play_bgm(a, bgm, 1.0F)) a->stage_bgm = bgm;
    }
    return a;
}

void ssb64_audio_destroy(Ssb64Audio *a)
{
    if (!a) return;
    if (a->mix) {
        au_mix_remove_tickers(a->mix, a);
        for (u32 i = 0; i < MAX_VOICES; i++) mix_kill(a, &a->vo[i], false);   // their PCM is ours
    }
    ssb64_music_free(a->music);
    for (u32 i = 0; i < MAX_SOUNDS; i++) free(a->pcm_data[i]);
    for (u32 k = 0; k < F_COUNT; k++) free(a->file[k]);
    free(a);
}

// --- tools and tests ------------------------------------------------------------------------------------

Ssb64AudioInfo ssb64_audio_info(const Ssb64Audio *a)
{
    Ssb64AudioInfo i = { a->nsounds, a->nscripts, a->narts, a->nlfos, a->bank_rate, a->nloops };
    return i;
}

// An articulation's program, walked to its end (0x70), its loop-back (0x90) or 256 ops.
static bool art_info(const Ssb64Audio *a, u16 art, Ssb64ScriptInfo *o)
{
    if (art >= a->narts) return false;
    u32 pc = table_entry(a, F_FTBL, art);
    for (u32 n = 0; n < 256; n++) {
        if (pc >= a->size[F_FTBL]) return false;
        u8 in = a->file[F_FTBL][pc++];
        if ((in & 0xF) & 0x8) {
            u8 p2 = byte_at(a, F_FTBL, &pc, 0);
            if (p2 & 0x80) pc++;
        }
        switch (in & 0xF0) {
        case 0x00: case 0x10: case 0x30: case 0x50: pc++; break;
        case 0x20: pc += 2; break;
        case 0x40:
            pc++;
            if (varint(a, F_FTBL, &pc) >= a->nlfos) return false;
            o->lfos++;
            break;
        case 0x60:
            if (varint(a, F_FTBL, &pc) >= a->nsounds) return false;
            o->waves++;
            break;
        case 0x70: case 0x90: return pc <= a->size[F_FTBL];
        case 0x80: break;
        default: return false;
        }
    }
    return true;
}

bool ssb64_audio_script_info(const Ssb64Audio *a, s32 id, Ssb64ScriptInfo *out)
{
    memset(out, 0, sizeof *out);
    if (!a || id < 0 || (u32)id >= a->nscripts) return false;
    u32 pc = table_entry(a, F_UCD, (u32)id), start = pc;
    u16 arts[64];
    u32 narts = 0;
    bool end = false;
    for (u32 n = 0; n < 4096 && !end; n++) {
        if (pc >= a->size[F_UCD]) return false;
        u8 in = a->file[F_UCD][pc++];
        if ((in & 0xF8) >= 0xD0) {
            switch (in) {
            case 0xD0: case 0xDB: end = true; break;   // the end, or the loop back (forever)
            case 0xD1: {
                u16 art = varint(a, F_UCD, &pc);
                if (art >= a->narts) return false;
                if (narts < 64) arts[narts++] = art;
                break;
            }
            case 0xD3: out->prio = byte_at(a, F_UCD, &pc, 0); break;
            case 0xDE: out->group = byte_at(a, F_UCD, &pc, 0); break;
            case 0xD2: case 0xD5: case 0xD6: case 0xD7: case 0xD8: case 0xDC: case 0xDD: pc++; break;
            case 0xD4: for (int i = 0; i < 6; i++) varint(a, F_UCD, &pc); break;
            case 0xD9:
                if (varint(a, F_UCD, &pc) >= a->nscripts) return false;
                out->forks++;
                break;
            case 0xDA: case 0xDF: case 0xE0: break;
            default: return false;
            }
        } else {
            if ((in & 7) == 7) varint(a, F_UCD, &pc);
            if (in & 0xF8) out->notes++;
        }
    }
    if (!end || pc > a->size[F_UCD]) return false;
    out->bytes = pc - start;
    out->arts = narts;
    for (u32 k = 0; k < narts; k++)
        if (!art_info(a, arts[k], out)) return false;
    return true;
}

s32 ssb64_audio_players(const Ssb64Audio *a)
{
    s32 n = 0;
    for (u8 i = a->pl_head; i != NONE; i = a->pl[i].next) n++;
    return n;
}

s32 ssb64_audio_voices(const Ssb64Audio *a)
{
    s32 n = 0;
    for (u8 i = a->vo_head; i != NONE; i = a->vo[i].next) n += a->vo[i].handle && au_voice_alive(a->mix, a->vo[i].handle);
    return n;
}

u32 ssb64_audio_refused(const Ssb64Audio *a) { return a->refused; }
