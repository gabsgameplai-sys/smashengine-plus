// ult_audio.c — Ultimate's sound, presentation side (see ult_audio.h). Not sim code: it runs on the
// frontend's thread between frames and never touches a World.
#include "ult_audio.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "au_idsp.h"
#include "sm_lock.h"
#include "ult_audio_data.h"
#include "ult_audio_opus.h"
#include "ult_fighter.h"
#include "ult_fighters.h"
#include "ult_costume.h"
#include "ult_fs.h"
#include "ult_game.h"
#include "ult_hash.h"
#include "ult_lua.h"
#include "ult_prc.h"
#include "ult_sound.h"
#include "ult_stage.h"
#include "ult_audio_stage.h"
#include "au_label.h"

// --- the sounds' labels (au_label.h) ------------------------------------------------------------------------------------------
// The statuses (FIGHTER_STATUS_KIND_*, ult_game.h's UST_*) as shared groups. The fighters' own statuses are numbered from 0x1E0
// (ult_status.c), the common specials 0x1DC..0x1DF. The Final Smash statuses aren't told apart (their sounds' names say "final").
static u8 ult_label_group(s32 st)
{
    if (st >= 0x1DC) return AU_GRP_SPECIAL;
    if (st >= 0x1A3 && st <= 0x1AA) return AU_GRP_DAMAGE;    // the sleeps
    switch (st) {
    case UST_APPEAL: return AU_GRP_TAUNT;
    case UST_ENTRY: return AU_GRP_ENTRY;
    case UST_DEAD: return AU_GRP_DEAD;
    case UST_ATTACK_S4_HOLD: case UST_ATTACK_LW4_HOLD: case UST_ATTACK_HI4_HOLD: return AU_GRP_CHARGE;
    case UST_ATTACK_S4_START: case UST_ATTACK_S4: case UST_ATTACK_LW4_START: case UST_ATTACK_LW4: case UST_ATTACK_HI4_START: case UST_ATTACK_HI4:
        return AU_GRP_SMASH;
    case UST_GUARD_DAMAGE: return AU_GRP_GUARD_HIT;
    case UST_CLIFF_ATTACK: return AU_GRP_ATTACK;
    case UST_ITEM_THROW: case UST_ITEM_THROW_DASH: return AU_GRP_ITEM;
    default: break;
    }
    if (st >= 0x1 && st <= 0x9) return AU_GRP_MOVE;
    if (st >= UST_JUMP_SQUAT && st <= UST_FLY) return AU_GRP_JUMP;
    if (st >= UST_LANDING && st <= UST_LANDING_FALL_SPECIAL) return AU_GRP_LAND;
    if (st >= UST_GUARD_ON && st <= UST_GUARD_OFF) return AU_GRP_GUARD;
    if (st >= UST_ESCAPE && st <= UST_ESCAPE_AIR) return AU_GRP_DODGE;
    if (st >= UST_ATTACK && st <= UST_ATTACK_AIR) return AU_GRP_ATTACK;
    if (st >= UST_CATCH && st <= UST_THROW) return AU_GRP_THROW;
    if (st >= UST_CAPTURE_PULLED && st <= UST_DAMAGE_FALL) return AU_GRP_DAMAGE;
    if (st >= UST_CLIFF_CATCH_MOVE && st <= UST_CLIFF_JUMP3) return AU_GRP_LEDGE;
    return AU_GRP_NONE;
}

// COLLISION_SOUND_ATTR_* (the hit sound table kHitSe's rows below) as an element; the attributes past MAGIC are fighters' own,
// named by kHitSe's comments
static u8 ult_label_hit_element(s32 t)
{
    switch (t) {
    case 0x01: case 0x02: case 0x04: case 0x05: case 0x06: case 0x0C: case 0x0D: case 0x0F: return AU_EL_PHYSICAL;
    case 0x03: case 0x0E: case 0x1D: return AU_EL_SLASH;
    case 0x07: case 0x36: return AU_EL_ELECTRIC;
    case 0x08: case 0x24: case 0x35: return AU_EL_FIRE;
    case 0x09: case 0x2A: return AU_EL_WATER;
    case 0x0A: return AU_EL_GRASS;
    case 0x0B: return AU_EL_EXPLOSIVE;
    case 0x10: return AU_EL_MAGIC;
    case 0x27: case 0x33: case 0x3A: return AU_EL_ELECTRIC;   // the blasters (a laser)
    default: return t > 0 ? AU_EL_PHYSICAL : AU_EL_NONE;
    }
}

// A hitbox: Hitbox.sound is attr | level << 8 (Ultimate keeps its collision_attr apart from Hitbox.element)
static u8 ult_label_element(u32 el, u32 sound, u32 game)
{
    (void)el, (void)game;
    return ult_label_hit_element((s32)(sound & 0xFF));
}

static const AuLabelMap kUltLabels = { "ultimate", SM_GAME_ULTIMATE, ult_label_group, ult_label_element, ult_label_hit_element, -11.0F };

#define MAX_BANKS 24
#define MAX_INST 96
#define MAX_STOPS 64
#define MAX_INHIBIT 64
#define RELEASE_FRAMES (AU_RATE / 40)   // a stop's key-off: 25 ms where the tone's own release isn't known (Bank.tp)
#define LEVEL_SE 0.50F                  // a 0 dB tone (x the tone's volume in the bank: Bank.tp)
#define LEVEL_VOICE 0.60F
#define POS_WEIGHT 0.5F
#define MUSIC_LEVEL 0.45F               // the songs are mastered near full scale; the game plays them under the effects

typedef struct Bank {
    char path[96];
    u8 *file, *labels;
    u32 size, labels_size;
    UltNus3Audio au;
    UltToneLabel tl;
    UltToneTree tree;        // the .nus3bank's container tones (none if the bank file is absent)
    UltToneParam *tp;        // and each tone's volume, pitch, fade-in and release (NULL then; claim ult.audio.nus3bank-tone-params)
    bool voice;
    s32 kind;                // the fighter whose bank it is (-1 the common one)
    u32 costumes;            // the costumes of that fighter it serves (bits; all for a shared bank)
    AuPcm *pcm;
    s16 **pcm_data;
    u8 *pcm_state;           // 0 not tried, 1 ok, 2 absent
} Bank;

typedef struct Inst {        // one playing sound
    u8 active, ducked, flags_bus;
    u8 loops;                // its sample loops (a weapon's removal stops it: USTOP_LOOPS)
    u32 release;             // a stop's fade-out, output frames (its tone's release)
    u32 voice;               // mixer handle
    u32 cause;               // the fx instance that started it
    s32 owner;
    u64 key_tick;
    u32 key_seq;
    u64 label, asked;        // the label playing, and the one the event named (a sequence's)
    u32 flags;               // USE_F_*
} Inst;

typedef struct Stop {
    u8 active;
    u32 cause;
    u16 n;
    u16 inst[MAX_INST];
    u32 icause[MAX_INST];    // each one's Inst.cause when the stop reached it: a slot that ended and was reused before the stop became final is not the stop's
} Stop;

typedef struct Inhibit {
    u8 active;
    u32 cause;
    s32 owner;
    u64 label, until;        // session ticks
} Inhibit;

#define ULT_NARRATION_BANK "sound/bank/narration/vc_narration_common"

struct UltAudio {
    AuMixer *mix;
    AuCause cause;                     // the sound being started (au_label.h): set by each spawn before start()
    UltFs *fs;
    bool play_local;                   // AuSetup.play_local: reads after the build from the cache only
    bool building;                     // (inside ult_audio_create: reads may extract)
    Bank bank[MAX_BANKS];
    u32 nbanks;
    UltSeq *seq;
    u32 nseq;
    bool (*who)(void *user, s32 entity, s32 *kind, s32 *costume);   // AuSetup's
    void *who_user;
    Inst inst[MAX_INST];
    Stop stop[MAX_STOPS];
    Inhibit inhibit[MAX_INHIBIT];
    u32 next_cause;
    // the song
    char song[96];
    u8 *song_file;
    u32 song_size;
    u64 song_source;             // ult_source() when it started (the loudness cache's key)
    UltOpusStream *opus;
    // the stage's own sounds (ult_audio_stage.h): a schedule of the match tick, played by ult_audio_stage
    UltStageSnd *ss;
    f32 ss_level[ULT_SSND_MAX];  // each sound's level (its tone's volume in the bank)
    u32 ss_voice[ULT_SSND_MAX];  // a loop's voice while it plays (0 none)
    s32 ss_off[ULT_SSND_MAX];    // and the match tick it keys off
    s32 ss_last;                 // the last tick played up to
    bool ss_sync;
};

// --- data ---------------------------------------------------------------------------------------------------

static u8 *read_file(UltAudio *a, const char *path, u32 *size)
{
    if (!a->fs) return NULL;
    if (a->play_local && !a->building) {   // play time: what is extracted already, else nothing (no ultx run, no wait for the lock)
        u8 *b = ult_fs_read_local(a->fs, path, size);
        if (!b) fprintf(stderr, "ultimate audio: %s isn't fetched yet: silent this time\n", path);
        return b;
    }
    sm_lock(SM_GAME_ULTIMATE);   // the loader is the importers' too (sm_lock.h)
    u8 *b = ult_fs_read(a->fs, path, size);
    sm_unlock(SM_GAME_ULTIMATE);
    return b;
}

// A bank: the .nus3audio and its .tonelabel (path without extension). False if either is missing.
static bool bank_try(UltAudio *a, const char *path, bool voice, s32 kind, u32 costumes)
{
    if (a->nbanks == MAX_BANKS) return false;
    char p[128];
    Bank *b = &a->bank[a->nbanks];
    memset(b, 0, sizeof *b);
    snprintf(b->path, sizeof b->path, "%s", path);
    snprintf(p, sizeof p, "%s.nus3audio", path);
    b->file = read_file(a, p, &b->size);
    snprintf(p, sizeof p, "%s.tonelabel", path);
    b->labels = b->file ? read_file(a, p, &b->labels_size) : NULL;
    if (!b->file || !b->labels || !ult_nus3audio_parse(b->file, b->size, &b->au) ||
        !ult_tonelabel_parse(b->labels, b->labels_size, &b->tl)) {
        ult_nus3audio_free(&b->au);
        ult_tonelabel_free(&b->tl);
        free(b->file);
        free(b->labels);
        memset(b, 0, sizeof *b);
        return false;
    }
    snprintf(p, sizeof p, "%s.nus3bank", path);
    u32 bsz;
    u8 *bf = read_file(a, p, &bsz);
    if (bf && ult_nus3bank_tree(bf, bsz, &b->tree) && b->tree.n != b->au.n) ult_tonetree_free(&b->tree);   // (not the entries' list)
    if (bf && b->au.n) {
        b->tp = calloc(b->au.n, sizeof *b->tp);
        if (b->tp && ult_nus3bank_params(bf, bsz, b->tp, b->au.n) != b->au.n) free(b->tp), b->tp = NULL;   // (likewise)
    }
    free(bf);
    b->voice = voice;
    b->kind = kind;
    b->costumes = costumes;
    b->pcm = calloc(b->au.n, sizeof *b->pcm);
    b->pcm_data = calloc(b->au.n, sizeof *b->pcm_data);
    b->pcm_state = calloc(b->au.n, 1);
    a->nbanks++;
    return true;
}

// A fighter's bank for one costume: the costume's own (<path>_c<NN>) where the game has one, else the
// fighter's (<path>); kind -1, the common bank (<path>). ref: sound/bank/fighter{,_voice}/
// {se,vc}_<name>_c00..c07 next to {se,vc}_<name>: Wii Fit Trainer's, Robin's, Corrin's, Inkling's, the
// Pokemon Trainer's, Cloud's, Bayonetta's and the Hero's costumes alternate banks, each Koopaling has
// its own, Pyra and Mythra have only the costumes' (claim ult.audio.costume-bank). A bank already
// loaded serves the costume too.
static void bank_load(UltAudio *a, const char *path, bool voice, s32 kind, s32 costume)
{
    char own[112];
    snprintf(own, sizeof own, "%s_c%02d", path, (int)(costume >= 0 && costume < 100 ? costume : 0));
    u32 bit = kind < 0 ? ~0u : costume >= 0 && costume < 32 ? 1u << costume : 1u;
    const char *cand[2] = { kind < 0 ? path : own, path };
    for (u32 c = 0; c < (kind < 0 ? 1u : 2u); c++) {
        for (u32 i = 0; i < a->nbanks; i++)
            if (!strcmp(a->bank[i].path, cand[c])) {
                a->bank[i].costumes |= bit;
                return;
            }
        if (bank_try(a, cand[c], voice, kind, bit)) return;
    }
    fprintf(stderr, "ultimate audio: no %s (its sounds stay silent)\n", path);
}

static void seq_load(UltAudio *a, const char *path)
{
    u32 n;
    u8 *f = read_file(a, path, &n);
    if (f) ult_sqb_parse(f, n, &a->seq, &a->nseq);
    free(f);
}

static const AuPcm *bank_pcm(Bank *b, u32 i)
{
    if (i >= b->au.n) return NULL;
    if (b->pcm_state[i]) return b->pcm_state[i] == 1 ? &b->pcm[i] : NULL;
    b->pcm_state[i] = 2;
    AuIdsp h;
    if (!au_idsp_parse(b->au.file + b->au.off[i], b->au.len[i], &h)) return NULL;
    u32 frames, ch;
    s16 *pcm = au_idsp_decode_all(&h, &frames, &ch);
    if (!pcm) return NULL;
    b->pcm_data[i] = pcm;
    u32 ls = h.loop && h.loop_start < frames ? h.loop_start : 0;
    b->pcm[i] = (AuPcm){ pcm, frames, h.rate, (u8)ch, (u8)(h.loop ? 1 : 0), ls };
    b->pcm_state[i] = 1;
    return &b->pcm[i];
}

// An entry with no audio of its own (size 0) is a tone the bank layers from others: Link's
// se_link_landing02 is se_link_landing02_ft and _soubi_01..03 (his boots, his gear), Sheik's and
// Cloud's steps likewise. The .nus3bank's container tones say which (claim ult.audio.nus3bank-containers,
// tones_of); for an entry it doesn't list, the first named part with audio stands in (claim
// ult.audio.layered-tones). Else the entry itself.
// A random group ("<x>_rand": Pyra's vc_eflame_smash_s_rand) is its "<x>_rand01".. or "<x>01".. entries,
// else one of its family's (Mythra's vc_elight_smash_s_rand: vc_elight_smash_l_rand01).
// A container tone of the .nus3bank (ULT_TONE_LAYERED / _RANDOM) is kept as it is: tones_of resolves it.
static u32 layer_of(const Bank *b, u32 k)
{
    if (b->au.len[k] || (k < b->tree.n && b->tree.kind[k])) return k;
    char nm[96];
    snprintf(nm, sizeof nm, "%s", b->au.name[k]);
    for (u32 pass = 0; pass < 4 && nm[0]; pass++) {
        if (pass == 1 || pass == 2) {   // without "_rand"; without the foot (Bayonetta's step_right_s: step_S01..)
            const char *cut = pass == 1 ? "_rand" : strstr(nm, "_right") ? "_right" : "_left";
            char *r = strstr(nm, cut);
            if (!r) continue;
            memmove(r, r + strlen(cut), strlen(r + strlen(cut)) + 1);
        }
        if (pass == 3) {   // the family: the name without its last "_part"
            char *u = strrchr(nm, '_');
            if (!u || u == nm) break;
            u[1] = 0;
        }
        size_t n = strlen(nm);
        for (u32 i = 0; i < b->au.n; i++)
            if (b->au.len[i] && !strncasecmp(b->au.name[i], nm, n) && b->au.name[i][n]) return i;
    }
    return k;
}

// The bank entry of a label: the owner's own banks first (its kind and costume; kind -1: not known),
// then any bank that has it.
static bool find_label_for(UltAudio *a, u64 h, s32 kind, s32 costume, Bank **bank, u32 *index)
{
    u32 bit = costume >= 0 && costume < 32 ? 1u << costume : 1u;
    for (u32 pass = kind < 0 ? 1u : 0u; pass < 2; pass++)
        for (u32 i = 0; i < a->nbanks; i++) {
            if (pass == 0 && (a->bank[i].kind != kind || !(a->bank[i].costumes & bit))) continue;
            s32 k = ult_tonelabel_find(&a->bank[i].tl, h);
            if (k >= 0 && (u32)k < a->bank[i].au.n) {
                *bank = &a->bank[i];
                *index = layer_of(&a->bank[i], (u32)k);
                return true;
            }
        }
    return false;
}

static bool find_label(UltAudio *a, u64 h, Bank **bank, u32 *index) { return find_label_for(a, h, -1, 0, bank, index); }

// Whose sounds an event's are (AuSetup.who): kind -1 if not known.
static void owner_of(const UltAudio *a, s32 entity, s32 *kind, s32 *costume)
{
    *kind = -1;
    *costume = 0;
    if (!a->who || !a->who(a->who_user, entity, kind, costume)) *kind = -1;
}

const AuPcm *ult_audio_label(UltAudio *a, u64 h, const char **name) { return ult_audio_label_for(a, h, -1, 0, name, NULL); }

const AuPcm *ult_audio_label_for(UltAudio *a, u64 h, s32 kind, s32 costume, const char **name, const char **bank)
{
    Bank *b;
    u32 i;
    if (name) *name = "";
    if (bank) *bank = "";
    if (!a || !find_label_for(a, h, kind, costume, &b, &i)) return NULL;
    u32 t[8];
    const u32 nt = ult_tonetree_resolve(&b->tree, i, 0, t, 8);   // (a container: its first pick's)
    for (u32 j = 0; j < nt; j++)
        if (t[j] < b->au.n && b->au.len[t[j]]) {
            i = t[j];
            break;
        }
    if (name) *name = b->au.name[i];
    if (bank) *bank = b->path;
    return bank_pcm(b, i);
}

static const UltSeq *seq_of(const UltAudio *a, u64 h)
{
    for (u32 i = 0; i < a->nseq; i++)
        if (a->seq[i].hash == h) return &a->seq[i];
    return NULL;
}

u64 ult_audio_seq_pick(const UltAudio *a, u64 h, u32 roll, bool *is_seq)
{
    const UltSeq *s = a ? seq_of(a, h) : NULL;
    if (is_seq) *is_seq = s != NULL;
    return s ? ult_seq_pick(s, roll) : h;
}

// The hit sound of each COLLISION_SOUND_ATTR_* (ATTACK's argument 35) by ATTACK_SOUND_LEVEL_* (argument 34: S, M, L, LL). This is the game's own table
// (claim ult.audio.hit-se-table: main 13.0.2, four hash40 labels per attribute, 0x8D attributes, read by play_hit_se), written here as names. A NULL past the first
// level means the level below (the game's LL cell of PUNCH / KICK / CUTUP / FIRE / HEAVY / RYU / KEN is a filler that no sound bank holds); a row of NULL plays
// nothing (NONE, GRASS, PEACHWEAPON, PACMAN_WATER: the game logs play_hit_se and no play_se). "0x.." is a label whose name is not known.
static const char *const kHitSe[0x8D][4] = {
    [0x00] = { NULL },   // NONE: none
    [0x01] = { "se_common_punch_hit_s", "se_common_punch_hit_m", "se_common_punch_hit_l" },   // PUNCH
    [0x02] = { "se_common_kick_hit_s", "se_common_kick_hit_m", "se_common_kick_hit_l" },   // KICK
    [0x03] = { "se_common_sword_hit_s", "se_common_sword_hit_m", "se_common_sword_hit_l" },   // CUTUP
    [0x04] = { "se_common_coin" },   // COIN
    [0x05] = { "0x145f72f948", "0x14a57dc42b", "0x14d27af4bd" },   // BAT
    [0x06] = { "0x11f7ba6efd", "0x110db5539e", "0x117ab26308" },   // HARISEN
    [0x07] = { "se_common_electric_hit_s", "se_common_electric_hit_m", "se_common_electric_hit_l", "se_common_electric_hit_ll" },   // ELEC
    [0x08] = { "se_common_fire_s", "se_common_fire_m", "se_common_fire_l" },   // FIRE
    [0x09] = { "se_common_water_hit_s", "se_common_water_hit_m", "se_common_water_hit_l", "se_common_water_hit_ll" },   // WATER
    [0x0A] = { NULL },   // GRASS: none
    [0x0B] = { "se_common_bomb_damage_s", "se_common_bomb_damage_m", "se_common_bomb_damage_l", "se_common_bomb_damage_ll" },   // BOMB
    [0x0C] = { NULL },   // PEACHWEAPON: none
    [0x0D] = { "se_snake_attack_s", "se_snake_attack_m", "se_snake_attack_l", "se_snake_attack_ll" },   // SNAKE
    [0x0E] = { "se_ike_attack_s", "se_ike_attack_m", "se_ike_attack_l" },   // IKE
    [0x0F] = { "se_dedede_hammer_attack_s", "se_dedede_hammer_attack_m", "se_dedede_hammer_attack_l", "se_dedede_hammer_attack_ll" },   // DEDEDE
    [0x10] = { "se_common_magic_hit_s", "se_common_magic_hit_m", "se_common_magic_hit_l", "se_common_magic_hit_ll" },   // MAGIC
    [0x11] = { "0x164cc10fb6" },   // KAMEHIT
    [0x12] = { "se_peach_hit_binta" },   // PEACH_BINTA
    [0x13] = { "se_peach_hit_fryingpan" },   // PEACH_FRYINGPAN
    [0x14] = { "se_peach_hit_golfclub" },   // PEACH_GOLF
    [0x15] = { "se_peach_hit_tennisracket" },   // PEACH_TENNIS
    [0x16] = { "0x141d26aeca" },   // PEACH_PARASOL
    [0x17] = { "se_daisy_hit_binta" },   // DAISY_BINTA
    [0x18] = { "se_daisy_hit_fryingpan" },   // DAISY_FRYINGPAN
    [0x19] = { "se_daisy_hit_golfclub" },   // DAISY_GOLF
    [0x1A] = { "se_daisy_hit_tennisracket" },   // DAISY_TENNIS
    [0x1B] = { "0x146de4d34b" },   // DAISY_PARASOL
    [0x1C] = { "se_lucario_attack_s", "se_lucario_attack_m", "se_lucario_attack_l", "se_lucario_attack_ll" },   // LUCARIO
    [0x1D] = { "se_marth_hit_s", "se_marth_hit_m", "se_marth_hit_l" },   // MARTH_SWORD
    [0x1E] = { "se_marth_final03" },   // MARTH_FINAL
    [0x1F] = { "0x1446c90558" },   // MARIO_COIN
    [0x20] = { "se_mario_final03" },   // MARIO_FINAL
    [0x21] = { "0x1402910fee" },   // LUIGI_COIN
    [0x22] = { "se_ness_smash_s01" },   // NESS_BAT
    [0x23] = { "se_common_frieze_s", "se_common_frieze_m", "se_common_frieze_l", "se_common_frieze_ll" },   // FREEZE
    [0x24] = { "se_mario_fireballhit" },   // MARIO_FIREBALL
    [0x25] = { "0x14dfc054e2" },   // MARIO_COIN_LAST
    [0x26] = { "se_mario_manthit" },   // MARIO_MANT
    [0x27] = { "se_fox_blasterhit" },   // FOX_BLASTER
    [0x28] = { "se_luigi_attackdash_hit" },   // LUIGI_ATTACKDASH
    [0x29] = { "se_luigi_smash_s02" },   // LUIGI_SMASH
    [0x2A] = { "se_common_water_hit_s", "se_common_water_hit_m", "se_common_water_hit_l", "se_common_water_hit_ll" },   // MARIO_WATER_PUMP
    [0x2B] = { "0x155ac8748c" },   // PACMAN_BELL
    [0x2C] = { "0x228904fac2" },   // GURUGURU_HIT
    [0x2D] = { "se_common_fire_s", "se_common_fire_m", "se_common_fire_l", "se_common_fire_ll" },   // LIZARDON_FIRE
    [0x2E] = { "0x179ecab26c" },   // TRAIN_HIT
    [0x2F] = { "0x1547af326a" },   // MARIOD_COIN_LAST
    [0x30] = { "se_mariod_manthit" },   // MARIOD_MANT
    [0x31] = { "0x1534257e4e" },   // MARIOD_CAPSULE
    [0x32] = { NULL },   // PACMAN_WATER: none
    [0x33] = { "se_miigunner_blasterhit" },   // MIIGUNNER_BLASTER
    [0x34] = { "se_reflet_finalhit_sword" },   // REFLET_FINAL_SWORD
    [0x35] = { "se_reflet_finalhit_fire" },   // REFLET_FINAL_FIRE
    [0x36] = { "se_reflet_finalhit_elec" },   // REFLET_FINAL_ELEC
    [0x37] = { "se_duckhunt_finalhit_s", "se_duckhunt_finalhit_m", "se_duckhunt_finalhit_l" },   // DUCKHUNT_FINAL
    [0x38] = { "se_shulk_final_hitdanban" },   // SHULK_FINAL_DANBAN
    [0x39] = { "se_shulk_final_hitriki" },   // SHULK_FINAL_RIKI
    [0x3A] = { "se_falco_blasterhit" },   // FALCO_BLASTER
    [0x3B] = { "se_ryu_hit_punch_s", "se_ryu_hit_punch_m", "se_ryu_hit_punch_l" },   // RYU_PUNCH
    [0x3C] = { "se_ryu_hit_kick_s", "se_ryu_hit_kick_m", "se_ryu_hit_kick_l" },   // RYU_KICK
    [0x3D] = { "se_lucas_smash_s01" },   // LUCAS_BAT
    [0x3E] = { "se_ryu_hit_final01" },   // RYU_FINAL01
    [0x3F] = { "se_ryu_hit_final02" },   // RYU_FINAL02
    [0x40] = { "se_ryu_hit_final03" },   // RYU_FINAL03
    [0x41] = { "se_cloud_hit_s", "se_cloud_hit_m", "se_cloud_hit_l", "se_cloud_hit_ll" },   // CLOUD_HIT
    [0x42] = { "se_cloud_smash_hit01" },   // CLOUD_SMASH_01
    [0x43] = { "se_cloud_smash_hit02" },   // CLOUD_SMASH_02
    [0x44] = { "se_cloud_smash_hit03" },   // CLOUD_SMASH_03
    [0x45] = { "se_cloud_final_hit01" },   // CLOUD_FINAL_01
    [0x46] = { "se_cloud_final_hit02" },   // CLOUD_FINAL_02
    [0x47] = { "se_cloud_final_hit03" },   // CLOUD_FINAL_03
    [0x48] = { "se_bayonetta_hit01" },   // BAYONETTA_HIT_01
    [0x49] = { "se_bayonetta_hit02" },   // BAYONETTA_HIT_02
    [0x4A] = { "se_yoshi_bite_hit" },   // YOSHI_BITE_HIT
    [0x4B] = { "se_yoshi_egg_hit" },   // YOSHI_EGG_HIT
    [0x4C] = { "se_roy_hit_s", "se_roy_hit_m", "se_roy_hit_l", "se_roy_hit" },   // ROY_HIT
    [0x4D] = { "se_chrom_hit_s", "se_chrom_hit_m", "se_chrom_hit_l", "se_chrom_hit" },   // CHROM_HIT
    [0x4E] = { "se_fox_tailhit" },   // FOX_TAIL
    [0x4F] = { "se_common_heavy_hit_s", "se_common_heavy_hit_m", "se_common_heavy_hit_l" },   // HEAVY
    [0x50] = { "se_common_slap_hit_s", "se_common_slap_hit_m", "se_common_slap_hit_l" },   // SLAP
    [0x51] = { "se_item_hammer_hit" },   // ITEM_HAMMER
    [0x52] = { "se_inkling_hit" },   // INKLING_HIT
    [0x53] = { "0x1441a4c141" },   // MARIO_LOCAL_COIN
    [0x54] = { "0x14d8ad90fb" },   // MARIO_LOCAL_COIN_LAST
    [0x55] = { "se_common_famicom_hit" },   // FAMICOM_HIT
    [0x56] = { "0x183b2cb656" },   // ZENIGAME_SHELLHIT
    [0x57] = { "0x14fba5dbbb" },   // SAMUS_SCREW
    [0x58] = { "0x15553cbeb5" },   // SAMUSD_SCREW
    [0x59] = { "0x148ca2eb2d" },   // SAMUS_SCREW_FINISH
    [0x5A] = { "0x15223b8e23" },   // SAMUSD_SCREW_FINISH
    [0x5B] = { "se_ken_hit_punch_s", "se_ken_hit_punch_m", "se_ken_hit_punch_l" },   // KEN_PUNCH
    [0x5C] = { "se_ken_hit_kick_s", "se_ken_hit_kick_m", "se_ken_hit_kick_l" },   // KEN_KICK
    [0x5D] = { "se_ken_hit_final01" },   // KEN_FINAL01
    [0x5E] = { "se_ken_hit_final02" },   // KEN_FINAL02
    [0x5F] = { "se_ken_hit_final03" },   // KEN_FINAL03
    [0x60] = { "se_shizue_hammer_hit" },   // SHIZUE_HAMMER
    [0x61] = { "se_simon_whip_hit" },   // SIMON_WHIP
    [0x62] = { "0x14d806ec2f" },   // SIMON_CROSS
    [0x63] = { "se_richter_whip_hit" },   // RICHTER_WHIP
    [0x64] = { "0x16d922bf31" },   // RICHTER_CROSS
    [0x65] = { "se_sheik_final_punch_hit" },   // SHEIK_FINAL_PUNCH
    [0x66] = { "se_sheik_final_kick_hit" },   // SHEIK_FINAL_KICK
    [0x67] = { "se_metaknight_final_hit" },   // METAKNIGHT_FINAL_HIT
    [0x68] = { "se_robot_final06_hit" },   // ROBOT_FINAL_HIT
    [0x69] = { "0x16486855f8", "0x16486855f8", "0x16486855f8", "0x1675087c48" },   // KEN_SHORYU
    [0x6A] = { "se_diddy_scratchhit" },   // DIDDY_SCRATCH
    [0x6B] = { "se_miienemyg_blasterhit" },   // MIIENEMYG_BLASTER
    [0x6C] = { "se_toonlink_hit_s", "se_toonlink_hit_m", "se_toonlink_hit_l" },   // TOONLINK_HIT
    [0x6D] = { "se_jack_gun_hit" },   // JACK_SHOT
    [0x6E] = { "se_brave_criticalhit" },   // BRAVE_CRITICALHIT
    [0x6F] = { "0x16bbd697f6" },   // BUDDY_WING
    [0x70] = { "se_dolly_hit_punch_s", "se_dolly_hit_punch_m", "se_dolly_hit_punch_l" },   // DOLLY_PUNCH
    [0x71] = { "se_dolly_hit_kick_s", "se_dolly_hit_kick_m", "se_dolly_hit_kick_l" },   // DOLLY_KICK
    [0x72] = { "se_dolly_hit_punch_critical" },   // DOLLY_CRITICAL
    [0x73] = { "se_dolly_superspecial_hit_critical" },   // DOLLY_SUPERSPECIAL01
    [0x74] = { "se_master_hit_axe" },   // MASTER_AXE
    [0x75] = { "0x15949e558f" },   // MASTER_ARROW_MAX
    [0x76] = { "se_master_hit_attack100end" },   // MASTER_ATTACK100END
    [0x77] = { "se_tantan_hit01_punch_s", "se_tantan_hit01_punch_m", "se_tantan_hit01_punch_l", "se_tantan_hit01_punch_ll" },   // TANTAN_PUNCH01
    [0x78] = { "se_tantan_hit02_punch_s", "se_tantan_hit02_punch_m", "se_tantan_hit02_punch_l" },   // TANTAN_PUNCH02
    [0x79] = { "se_tantan_hit03_punch_s", "se_tantan_hit03_punch_m", "se_tantan_hit03_punch_l" },   // TANTAN_PUNCH03
    [0x7A] = { "se_tantan_final02_hit" },   // TANTAN_FINAL
    [0x7B] = { "se_cloud_final_append_hit01" },   // CLOUD_FINAL_APPEND_HIT01
    [0x7C] = { "se_cloud_final_append_hit02", "0x1be764d6a4", "se_cloud_final_append_hit02" },   // CLOUD_FINAL_APPEND_HIT02
    [0x7D] = { "se_eflame_final_hit" },   // FLAME_FINAL
    [0x7E] = { "se_demon_hit_punch_s01", "se_demon_hit_punch_m", "se_demon_hit_punch_l01" },   // DEMON_PUNCH01
    [0x7F] = { "se_demon_hit_punch_s02", "se_demon_hit_punch_m", "se_demon_hit_punch_l02" },   // DEMON_PUNCH02
    [0x80] = { "se_demon_hit_kick_s", "se_demon_hit_kick_m", "se_demon_hit_kick_l" },   // DEMON_KICK
    [0x81] = { "se_demon_hit_catchattack" },   // DEMON_CATCHATTACK
    [0x82] = { "se_demon_hit_final04" },   // DEMON_FINAL
    [0x83] = { "se_demon_throwcommand_hit" },   // DEMON_THROWCOMMAND
    [0x84] = { "se_demon_hit_attacksquat4" },   // DEMON_ATTACKSQUAT4
    [0x85] = { "se_demon_hit_attacklw3" },   // DEMON_ATTACKLW3
    [0x86] = { "0x14b9ab0e3a" },   // DEMON_APPEAL
    [0x87] = { "se_trail_hit_slash_s01", "se_trail_hit_slash_m01", "se_trail_hit_slash_l01" },   // TRAIL_SLASH
    [0x88] = { "se_trail_hit_stab_s01", "se_trail_hit_stab_m01" },   // TRAIL_STAB
    [0x89] = { "se_trail_hit_cleave_s01", "se_trail_hit_cleave_m01" },   // TRAIL_CLEAVE
    [0x8A] = { "se_trail_hit_cleave_single_m01", "se_trail_hit_cleave_single_m01", "se_trail_hit_cleave_single_l01" },   // TRAIL_CLEAVE_SINGLE
    [0x8B] = { "se_trail_hit_kick_l" },   // TRAIL_KICK
    [0x8C] = { "se_trail_hit_final_01" },   // TRAIL_FINAL
};

u64 ult_audio_hit_label(u32 attr, u32 level)
{
    if (attr == 0xFE || attr >= 0x8D) return 0;   // (0xFE: a weapon with a hit label of its own plays it as its own event, ult_sound_native.c)
    if (level > 3) level = 3;
    const char *nm = NULL;
    for (s32 k = (s32)level; k >= 0 && !nm; k--) nm = kHitSe[attr][k];
    if (!nm) return 0;
    if (nm[0] == '0' && nm[1] == 'x') return strtoull(nm, NULL, 16);
    return ult_hash40(nm);
}

// --- the song ---------------------------------------------------------------------------------------------

static bool load_prc(UltAudio *a, const char *path, UltPrc *out)
{
    u32 n;
    u8 *b = read_file(a, path, &n);
    if (!b) return false;
    char e[128];
    bool ok = ult_prc_parse(b, n, out, e, sizeof e);
    free(b);
    return ok;
}

static const UltParam *find_row(const UltParam *list, const char *key, u64 value)
{
    for (u32 i = 0; list && i < list->n; i++) {
        const UltParam *k = ult_prc_getn(ult_prc_at(list, i), key);
        if (k && k->type == ULT_P_HASH && k->h == value) return ult_prc_at(list, i);
    }
    return NULL;
}

static u64 hget(const UltParam *st, const char *key)
{
    const UltParam *p = st ? ult_prc_getn(st, key) : NULL;
    return p && p->type == ULT_P_HASH ? p->h : 0;
}

// The stage's song, by its playlist's weights for the stage's setting: data_name0 into out.
// ref: ui_stage_db / ui_bgm_db (research/survey/audio.md §2 Ultimate, "Music (v)").
// A ui_bgm_db row's stream (ui_bgm_id -> stream_set_id -> info0 -> assigned_info's stream_id ->
// stream_property.data_name0).
static bool bgm_stream(const UltPrc *bg, u64 bgm, char *out, size_t n)
{
    const UltParam *b = bgm ? find_row(ult_prc_getn(&bg->root, "db_root"), "ui_bgm_id", bgm) : NULL;
    const UltParam *ss = find_row(ult_prc_getn(&bg->root, "stream_set"), "stream_set_id", hget(b, "stream_set_id"));
    const UltParam *ai = find_row(ult_prc_getn(&bg->root, "assigned_info"), "info_id", hget(ss, "info0"));
    const UltParam *sp = find_row(ult_prc_getn(&bg->root, "stream_property"), "stream_id", hget(ai, "stream_id"));
    const UltParam *dn = sp ? ult_prc_getn(sp, "data_name0") : NULL;
    if (!dn || dn->type != ULT_P_STR || !dn->s || !dn->s[0]) return false;
    snprintf(out, n, "%s", dn->s);
    return true;
}

static bool stage_song(UltAudio *a, const char *folder, char *out, size_t n)
{
    UltPrc st, bg;
    if (!load_prc(a, "ui/param/database/ui_stage_db.prc", &st)) return false;
    bool ok = false;
    if (load_prc(a, "ui/param/database/ui_bgm_db.prc", &bg)) {
        char id[96];
        snprintf(id, sizeof id, "ui_stage_%s", folder);
        const UltParam *row = find_row(ult_prc_getn(&st.root, "db_root"), "ui_stage_id", ult_hash40(id));
        u64 set = hget(row, "bgm_set_id");
        s64 setting = row ? ult_prc_int(ult_prc_getn(row, "bgm_setting_no")) : 0;
        const UltParam *list = set ? ult_prc_get(&bg.root, set) : NULL;
        // the playlist's weighted pick for the setting (the game rolls; here a fixed roll of the stage's
        // name, so every run plays the same song: divergence ult.audio.bgm-pick)
        char ko[32];
        snprintf(ko, sizeof ko, "incidence%d", (int)setting);
        u32 total = 0;
        for (u32 i = 0; list && i < list->n; i++) total += (u32)ult_prc_int(ult_prc_getn(ult_prc_at(list, i), ko));
        u64 bgm = 0;
        if (total) {
            u32 r = (ult_crc32(folder, strlen(folder)) * 2654435761u) % total;
            for (u32 i = 0; i < list->n && !bgm; i++) {
                u32 w = (u32)ult_prc_int(ult_prc_getn(ult_prc_at(list, i), ko));
                if (r < w) bgm = hget(ult_prc_at(list, i), "ui_bgm_id");
                else r -= w;
            }
        }
        ok = bgm_stream(&bg, bgm, out, n);
        ult_prc_free(&bg);
    }
    ult_prc_free(&st);
    return ok;
}

// A track chosen by its ui_bgm id without the prefix ("crs2_02_senjyou": the inventory's id, the stage-track
// popup's from data/picks.toml): its stream's data name.
static bool song_by_id(UltAudio *a, const char *id, char *out, size_t n)
{
    UltPrc bg;
    if (!load_prc(a, "ui/param/database/ui_bgm_db.prc", &bg)) return false;
    char key[112];
    snprintf(key, sizeof key, "ui_bgm_%s", id);
    bool ok = bgm_stream(&bg, ult_hash40(key), out, n);
    ult_prc_free(&bg);
    if (!ok) fprintf(stderr, "ultimate audio: no track %s\n", key);
    return ok;
}

static u32 song_read(void *user, s16 *out, u32 frames)
{
    UltAudio *a = user;
    return a->opus ? ult_opus_read(a->opus, out, frames) : 0;
}

static void play_song(UltAudio *a, const char *name)
{
    char path[160];
    snprintf(path, sizeof path, "stream:/sound/bgm/bgm_%s.nus3audio", name);
    u32 n;
    u8 *f = read_file(a, path, &n);
    UltNus3Audio au;
    if (!f || !ult_nus3audio_parse(f, n, &au)) {
        fprintf(stderr, "ultimate audio: no %s\n", path);
        free(f);
        return;
    }
    UltOpusStream *s = au.n ? ult_opus_open(f + au.off[0], au.len[0]) : NULL;
    ult_nus3audio_free(&au);
    if (!s) {
        if (!ult_opus_available()) fprintf(stderr, "ultimate audio: built without libopus: %s is silent\n", name);
        free(f);
        return;
    }
    a->song_file = f;
    a->song_size = n;
    a->song_source = ult_source();
    a->opus = s;
    snprintf(a->song, sizeof a->song, "%s", name);
    AuStream st = { a, ult_opus_rate(s), song_read };
    au_music_play(a->mix, &st, MUSIC_LEVEL, AU_RATE / 20);
}

const char *ult_audio_song(const UltAudio *a) { return a && a->opus ? a->song : ""; }

bool ult_audio_play_song(UltAudio *a, const char *name)
{
    if (!a || !name || !a->mix) return false;
    if (a->opus) {   // the song that plays goes first: the mixer must not read it again
        if (a->mix->music.user == a) a->mix->music.read = NULL, a->mix->music_on = false;
        ult_opus_close(a->opus);
        free(a->song_file);
        a->opus = NULL, a->song_file = NULL;
    }
    play_song(a, name);
    return a->opus != NULL;
}


// --- sounds -------------------------------------------------------------------------------------------------

u32 ult_audio_event_roll(const FxInst *fi)
{
    u32 h = (u32)fi->tick * 2654435761u ^ (u32)fi->ev.entity * 40503u ^ fi->ev.seq * 97u;
    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    return h;
}

// SM_SFX_LOG=1: each sound started and each stop that ends one, on stderr (the app and ultimatesim alike; brawl_audio.c's switch)
static bool sfx_log(void)
{
    static int on = -1;
    if (on < 0) on = getenv("SM_SFX_LOG") != NULL;
    return on != 0;
}

static const char *inst_name(UltAudio *a, u64 label)
{
    const char *nm = NULL;
    return ult_audio_label(a, label, &nm) && nm && nm[0] ? nm : "?";
}

static bool older(const Inst *in, const FxInst *fi)
{
    return in->key_tick < fi->tick || (in->key_tick == fi->tick && in->key_seq < fi->ev.seq);
}

static Inst *inst_new(UltAudio *a)
{
    Inst *best = NULL;
    for (u32 i = 0; i < MAX_INST; i++) {
        Inst *in = &a->inst[i];
        if (in->active && !au_voice_alive(a->mix, in->voice)) in->active = 0;
        if (!in->active) return in;
        if (!best || in->key_tick < best->key_tick) best = in;
    }
    au_voice_release(a->mix, best->voice, RELEASE_FRAMES);   // full: the oldest gives way
    best->active = 0;
    return best;
}

static bool inhibited(UltAudio *a, s32 owner, u64 label, u64 tick)
{
    for (u32 i = 0; i < MAX_INHIBIT; i++) {
        const Inhibit *h = &a->inhibit[i];
        if (h->active && h->owner == owner && h->label == label && tick < h->until) return true;
    }
    return false;
}

static void start_pcm(UltAudio *a, FxInst *fi, const Bank *b, u32 tone, const AuPcm *p, u64 label, u64 asked, u32 flags, bool pos3d);

// The owner's looping sound of this label is playing (older than the event, not stopped): a second play of it would only double it. Olimar's Winged Pikmin flight
// plays its flap loop se_pikmin_special_h01 at every other flap and stops only the handle it kept last (lua2cpp_pikmin SPECIAL_HI's exec, the call trace of the
// 2026-12-05 playtest), so the loops piled up one a flap; one plays (claim ult.audio.loop-once)
static bool loop_playing(UltAudio *a, s32 owner, u64 label, const FxInst *fi)
{
    for (u32 i = 0; i < MAX_INST; i++) {
        const Inst *in = &a->inst[i];
        if (in->active && in->loops && !in->ducked && in->owner == owner && in->label == label && older(in, fi) && au_voice_alive(a->mix, in->voice)) return true;
    }
    return false;
}

static void start(UltAudio *a, FxInst *fi, u64 label, u64 asked, u32 flags, bool pos3d)
{
    Bank *b;
    u32 idx;
    s32 owner = fi->ev.entity, okind, ocostume;
    owner_of(a, owner, &okind, &ocostume);
    if (!label || !find_label_for(a, label, okind, ocostume, &b, &idx)) return;
    // a container tone (.nus3bank): a random one's pick, a layered one's every part (the roll apart from the sequence's)
    u32 tones[8];
    const u32 nt = ult_tonetree_resolve(&b->tree, idx, ult_audio_event_roll(fi) * 2654435761u + 0x5bd1e995u, tones, 8);
    bool cut = false;
    for (u32 j = 0; j < nt; j++) {
        const AuPcm *p = bank_pcm(b, tones[j]);
        if (!p) continue;
        if (p->loop && loop_playing(a, owner, label, fi)) continue;   // (the same loop isn't stacked on itself: claim ult.audio.loop-once)
        if (b->voice && !cut)   // a fighter's new voice cuts its last one
            for (u32 i = 0; i < MAX_INST; i++) {
                Inst *o = &a->inst[i];
                if (o->active && o->owner == owner && o->flags_bus == AU_BUS_VOICE && older(o, fi))
                    au_voice_release(a->mix, o->voice, RELEASE_FRAMES);
            }
        cut = true;
        start_pcm(a, fi, b, tones[j], p, label, asked, flags, pos3d);
    }
}

// A tone plays at its bank's volume, pitch and fade-in, and a stop fades it out over its release (claim ult.audio.nus3bank-tone-params:
// Piranha Plant's Piranhacopter loop, se_packun_special_H01, gives way at the status end over 500 ms to H04, the same recording 5.6 dB
// down, 400 cents lower, rising over 300 ms; then to H03 for the helpless fall)
static void start_pcm(UltAudio *a, FxInst *fi, const Bank *b, u32 tone, const AuPcm *p, u64 label, u64 asked, u32 flags, bool pos3d)
{
    s32 owner = fi->ev.entity;
    const UltToneParam *tp = b->tp && tone < b->au.n && b->tp[tone].ok ? &b->tp[tone] : NULL;
    Inst *in = inst_new(a);
    AuVoiceDesc d = { p, b->voice ? LEVEL_VOICE : LEVEL_SE, 0.5F, 1.0F, b->voice ? AU_BUS_VOICE : AU_BUS_SFX,
                      (u8)(b->voice ? 2 : 1), owner, pos3d ? POS_WEIGHT : 0.0F, (u32)(in - a->inst), 0, 0 };
    if (tp) d.vol *= powf(10.0F, tp->db / 20.0F), d.pitch = exp2f(tp->cents / 1200.0F);
    a->cause.id = (u32)label;
    au_label_apply(&d, &a->cause, inst_name(a, label));
    u32 h = au_voice_start(a->mix, &d);
    if (!h) return;
    if (tp && tp->attack_ms) au_voice_fade_in(a->mix, h, (u32)tp->attack_ms * (AU_RATE / 1000));
    memset(in, 0, sizeof *in);
    in->active = 1;
    in->voice = h;
    in->cause = fi->user;
    in->owner = owner;
    in->key_tick = fi->tick;
    in->key_seq = fi->ev.seq;
    in->label = label;
    in->asked = asked;
    in->flags = flags;
    in->flags_bus = (u8)d.bus;
    in->loops = p->loop;
    in->release = tp ? (u32)tp->release_ms * (AU_RATE / 1000) : RELEASE_FRAMES;
    if (!in->release) in->release = AU_CANCEL_FRAMES;
    if (sfx_log())
        fprintf(stderr, "sfx: tick %llu ent %d play %s flags 0x%x%s\n", (unsigned long long)fi->tick, owner, inst_name(a, label), flags, p->loop ? " loop" : "");
}

static void spawn_se(UltAudio *a, FxInst *fi)
{
    const u32 *g = fi->ev.args;
    u64 asked = (u64)(g[USE_LABEL_HI] & 0xFF) << 32 | g[USE_LABEL];
    u32 flags = g[USE_FLAGS];
    fi->user = ++a->next_cause;
    if (inhibited(a, fi->ev.entity, asked, fi->tick)) return;
    // the status code's own plays (USE_F_LUA, ult_lua_fx.c) and the engine's hand-made ones for the same status code (the blowaway, the clank, the shield's
    // break: ult_sound.c) are one sound: the second of the same label from the same owner within 3 frames, one of them the status code's, is dropped
    for (u32 i = 0; i < MAX_INST; i++) {
        const Inst *in = &a->inst[i];
        if (in->active && in->owner == fi->ev.entity && in->asked == asked && ((in->flags ^ flags) & USE_F_LUA) && fi->tick >= in->key_tick && fi->tick - in->key_tick <= 3) return;
        // `if !is_playing(label) { play(label) }` in the status code (USE_F_UNLESS_PLAYING, ult_lua_fx.c): the owner's earlier one still sounding, not stopped,
        // answers yes and the play is not made (claim ult.audio.is-playing: Kirby's full-charge Hammer Flip loop asked every frame)
        if ((flags & USE_F_UNLESS_PLAYING) && in->active && in->owner == fi->ev.entity && in->asked == asked && !in->ducked && older(in, fi) &&
            au_voice_alive(a->mix, in->voice))
            return;
    }
    u64 label = ult_audio_seq_pick(a, asked, ult_audio_event_roll(fi), NULL);
    au_cause_take(&a->cause, &kUltLabels, &fi->ev,
                  (flags & USE_F_STEP) ? AU_LABEL_STEP : (flags & USE_F_LANDING) ? AU_LABEL_LAND : (flags & USE_F_FLY) ? AU_LABEL_VOICE : 0,
                  (u32)label, -1, 0, -1);
    start(a, fi, label, asked, flags, !(flags & USE_F_NO3D));
}

static void spawn_stop(UltAudio *a, FxInst *fi)
{
    const u32 *g = fi->ev.args;
    u64 label = (u64)(g[1] & 0xFF) << 32 | g[0];
    u32 sflags = g[2];
    Stop *st = NULL;
    for (u32 i = 0; i < MAX_STOPS && !st; i++)
        if (!a->stop[i].active) st = &a->stop[i];
    if (!st) return;
    memset(st, 0, sizeof *st);
    st->active = 1;
    st->cause = fi->user = ++a->next_cause;
    for (u32 i = 0; i < MAX_INST; i++) {
        Inst *in = &a->inst[i];
        if (!in->active || in->owner != fi->ev.entity || !older(in, fi)) continue;
        bool hit = (sflags & USTOP_LOOPS) ? in->loops && !(in->flags & USE_F_REMAIN)
                 : (sflags & USTOP_STATUS) ? (in->flags & USE_F_STATUS) && !(in->flags & USE_F_REMAIN)
                   : (sflags & USTOP_LOW32) ? label && ((u32)in->asked == (u32)label || (u32)in->label == (u32)label)   // (a handle: the label's low word, ult_lua_fx.c)
                   : !label ? true   // (0/0 and no flags: every sound the owner holds, ult_sound_stop_all)
                            : (in->label == label || in->asked == label);
        if (!hit) continue;
        in->ducked++;
        au_voice_duck(a->mix, in->voice, true);
        st->icause[st->n] = in->cause;
        st->inst[st->n++] = (u16)i;
    }
}

static void spawn_inhibit(UltAudio *a, FxInst *fi)
{
    const u32 *g = fi->ev.args;
    fi->user = ++a->next_cause;
    Inhibit *h = NULL;
    for (u32 i = 0; i < MAX_INHIBIT && !h; i++)
        if (!a->inhibit[i].active || fi->tick >= a->inhibit[i].until) h = &a->inhibit[i];
    if (!h) return;
    *h = (Inhibit){ 1, fi->user, fi->ev.entity, (u64)(g[1] & 0xFF) << 32 | g[0], fi->tick + g[2] };
}

// The label a hit plays (ult_audio_hit_label), or the punch set's when no loaded bank holds it.
u64 ult_audio_hit_pick(UltAudio *a, u32 attr, u32 level)
{
    u64 label = ult_audio_hit_label(attr, level);
    if (!label || !a) return label;
    Bank *b;
    u32 i;
    if (!find_label(a, label, &b, &i)) label = ult_audio_hit_label(1, level);   // (its bank isn't loaded)
    return label;
}

static void spawn_hit(UltAudio *a, FxInst *fi)
{
    fi->user = ++a->next_cause;
    u64 label = ult_audio_hit_pick(a, fi->ev.args[0], fi->ev.args[1]);
    if (!label) return;
    au_cause_take(&a->cause, &kUltLabels, &fi->ev, AU_HINT_HIT, (u32)label, (s32)fi->ev.args[1], 4, (s32)fi->ev.args[0]);
    start(a, fi, label, 0, 0, true);
}

static bool want(void *self, const SimEvent *ev)
{
    (void)self;
    return ev->game == SM_GAME_ULTIMATE && ((ev->kind >= ULT_EV_SE && ev->kind <= ULT_EV_HIT_SE) || ev->kind == SM_EV_NARRATE);
}

// The narrator's label for an SmCall (vc_narration_common's tonelabel; claim ult.audio.narration), NULL none
static const char *const kUltCallLabels[SM_CALL_COUNT] = {
    [SM_CALL_READY] = "vc_narration_ready",   [SM_CALL_3] = "vc_narration_three",
    [SM_CALL_2] = "vc_narration_two",         [SM_CALL_1] = "vc_narration_one",
    [SM_CALL_GO] = "vc_narration_go",         [SM_CALL_GAME] = "vc_narration_gameset",
    [SM_CALL_TIME] = "vc_narration_timeup",   [SM_CALL_SUDDEN_DEATH] = "vc_narration_suddendeath",
    [SM_CALL_NO_CONTEST] = "vc_menu_narration_nocontest", [SM_CALL_WINS] = "vc_narration_result_win_singular",
};

// The narrator's name for a fighter kind (kUltKindNames index): its bank and label; false none. The labels are
// ui_chara_db's characall_label_c00 of the kind's row (the select screen's and the results' call; the Pokemon
// Trainer's three Pokemon share the Trainer's, the Ice Climbers one, the Mii fighters' c00 is their _c01 line); the
// base game's are in vc_narration_characall, each DLC fighter's in a bank of its own (Pyra and Mythra's together).
// Other costumes' lines (the female Villager, Robin, Inkling..., Bowser Jr.'s Koopalings, Alph, Alex) come from
// ult_costume.h when the event names the costume (SM_EV_NARRATE's args[3]). Giga Bowser and the Fighting Mii Team have none.
// ref: data.arc ui/param/database/ui_chara_db.prc (characall_label_c00..c07; claim ult.audio.characall)
bool ult_audio_name_label(s32 kind, const char **bank, const char **label)
{
#define BANK "sound/bank/narration/vc_narration_characall"
#define CALL "vc_narration_characall_"
    static const struct { const char *kind, *bank, *label; } kNames[] = {
        { "mario", BANK, CALL "mario" }, { "donkey", BANK, CALL "donkey" },
        { "link", BANK, CALL "link" }, { "samus", BANK, CALL "samus" },
        { "yoshi", BANK, CALL "yoshi" }, { "kirby", BANK, CALL "kirby" },
        { "fox", BANK, CALL "fox" }, { "pikachu", BANK, CALL "pikachu" },
        { "luigi", BANK, CALL "luigi" }, { "ness", BANK, CALL "ness" },
        { "captain", BANK, CALL "captain" }, { "purin", BANK, CALL "purin" },
        { "peach", BANK, CALL "peach" }, { "koopa", BANK, CALL "koopa" },
        { "popo", BANK, CALL "iceclimber" }, { "nana", BANK, CALL "iceclimber" },
        { "sheik", BANK, CALL "sheik" }, { "zelda", BANK, CALL "zelda" },
        { "mariod", BANK, CALL "mariod" }, { "pichu", BANK, CALL "pichu" },
        { "falco", BANK, CALL "falco" }, { "marth", BANK, CALL "marth" },
        { "younglink", BANK, CALL "younglink" }, { "ganon", BANK, CALL "ganon" },
        { "mewtwo", BANK, CALL "mewtwo" }, { "roy", BANK, CALL "roy_append" },
        { "gamewatch", BANK, CALL "gamewatch" }, { "metaknight", BANK, CALL "metaknight" },
        { "pit", BANK, CALL "pit" }, { "szerosuit", BANK, CALL "szerosuit" },
        { "wario", BANK, CALL "wario" }, { "snake", BANK, CALL "snake" },
        { "ike", BANK, CALL "ike" }, { "pzenigame", BANK, CALL "poketrainer" },
        { "pfushigisou", BANK, CALL "poketrainer" }, { "plizardon", BANK, CALL "poketrainer" },
        { "diddy", BANK, CALL "diddy" }, { "lucas", BANK, CALL "lucas" },
        { "sonic", BANK, CALL "sonic" }, { "dedede", BANK, CALL "dedede" },
        { "pikmin", BANK, CALL "pikmin" }, { "lucario", BANK, CALL "lucario" },
        { "robot", BANK, CALL "robot" }, { "toonlink", BANK, CALL "toonlink" },
        { "wolf", BANK, CALL "wolf" }, { "murabito", BANK, CALL "murabito" },
        { "rockman", BANK, CALL "rockman" }, { "wiifit", BANK, CALL "wiifit" },
        { "rosetta", BANK, CALL "rosetta" }, { "littlemac", BANK, CALL "littlemac" },
        { "gekkouga", BANK, CALL "gekkouga" }, { "palutena", BANK, CALL "palutena" },
        { "pacman", BANK, CALL "pacman" }, { "reflet", BANK, CALL "reflet" },
        { "shulk", BANK, CALL "shulk" }, { "koopajr", BANK, CALL "koopajr" },
        { "duckhunt", BANK, CALL "duckhunt" }, { "ryu", BANK, CALL "ryu" },
        { "cloud", BANK, CALL "cloud" }, { "kamui", BANK, CALL "kamui" },
        { "bayonetta", BANK, CALL "bayonetta" }, { "inkling", BANK, CALL "inkling" },
        { "ridley", BANK, CALL "ridley" }, { "simon", BANK, CALL "simon" },
        { "krool", BANK, CALL "krool" }, { "shizue", BANK, CALL "shizue" },
        { "gaogaen", BANK, CALL "gaogaen" }, { "packun", BANK "_packun", CALL "packun" },
        { "jack", BANK "_jack", CALL "jack" }, { "brave", BANK "_brave", CALL "brave" },
        { "buddy", BANK "_buddy", CALL "buddy" }, { "dolly", BANK "_dolly", CALL "dolly" },
        { "master", BANK "_master", CALL "master" }, { "tantan", BANK "_tantan", CALL "tantan" },
        { "pickel", BANK "_pickel", CALL "pickel" }, { "demon", BANK "_demon", CALL "demon" },
        { "trail", BANK "_trail", CALL "trail" }, { "eflame", BANK "_element", CALL "eflame" },
        { "elight", BANK "_element", CALL "elight" }, { "edge", BANK "_edge", CALL "edge" },
        { "miifighter", BANK, CALL "miifighter_c01" }, { "miiswordsman", BANK, CALL "miisword_c01" },
        { "miigunner", BANK, CALL "miigunner_c01" }, { "samusd", BANK, CALL "dsamus" },
        { "daisy", BANK, CALL "daisy" }, { "lucina", BANK, CALL "lucina" },
        { "chrom", BANK, CALL "chrom" }, { "pitb", BANK, CALL "pitb" },
        { "ken", BANK, CALL "ken" }, { "richter", BANK, CALL "richter" },
    };
#undef BANK
#undef CALL
    const char *k = ult_kind_name(kind);
    for (u32 i = 0; k && i < sizeof kNames / sizeof kNames[0]; i++)
        if (!strcmp(kNames[i].kind, k)) {
            *bank = kNames[i].bank;
            *label = kNames[i].label;
            return true;
        }
    return false;
}

// A bank by its path (without the extension), loaded if it isn't; NULL if it can't be
static Bank *bank_need(UltAudio *a, const char *path)
{
    for (u32 i = 0; i < a->nbanks; i++)
        if (!strcmp(a->bank[i].path, path)) return &a->bank[i];
    return bank_try(a, path, true, -1, ~0u) ? &a->bank[a->nbanks - 1] : NULL;
}

// SM_EV_NARRATE: the narrator's line, centred, on the voice bus
static void spawn_narrate(UltAudio *a, FxInst *fi)
{
    fi->user = ++a->next_cause;
    u32 c = fi->ev.args[0];
    Bank *b;
    u32 idx;
    const char *bank, *label;
    if (c == SM_CALL_NAME) {   // (its bank loaded when first called)
        if (fi->ev.nargs < 3 || fi->ev.args[1] != SM_GAME_ULTIMATE || !ult_audio_name_label((s32)fi->ev.args[2], &bank, &label)) return;
        Bank *nb = bank_need(a, bank);
        s32 k = -1;
        UltCostumeInfo ci;   // (args[3]: the costume + 1: its own call where it has one, ult_costume.h)
        if (nb && fi->ev.nargs >= 4 && fi->ev.args[3] && ult_costume_info((s32)fi->ev.args[2], (s32)fi->ev.args[3] - 1, &ci)) {
            if (ci.call) k = ult_tonelabel_find(&nb->tl, ci.call);
            if (k < 0 && ci.call_alt) k = ult_tonelabel_find(&nb->tl, ci.call_alt);
        }
        if (nb && k < 0) k = ult_tonelabel_find(&nb->tl, ult_hash40(label));
        if (k < 0 || (u32)k >= nb->au.n) return;
        b = nb;
        idx = layer_of(nb, (u32)k);
    } else if (c >= SM_CALL_COUNT || !kUltCallLabels[c] || !find_label(a, ult_hash40(kUltCallLabels[c]), &b, &idx)) {
        return;
    }
    const AuPcm *p = bank_pcm(b, idx);
    if (!p) return;
    Inst *in = inst_new(a);
    AuVoiceDesc d = { p, LEVEL_VOICE, 0.5F, 1.0F, AU_BUS_VOICE, 3, -1, 0.0F, (u32)(in - a->inst), 0, 0 };
    AuCause cz;
    au_cause_hint(&cz, &kUltLabels, AU_LABEL_NARRATOR, c);
    au_label_apply(&d, &cz, c == SM_CALL_NAME ? label : kUltCallLabels[c]);
    u32 h = au_voice_start(a->mix, &d);
    if (!h) return;
    memset(in, 0, sizeof *in);
    in->active = 1;
    in->voice = h;
    in->cause = fi->user;
    in->owner = -1;
    in->key_tick = fi->tick;
    in->key_seq = fi->ev.seq;
    in->release = RELEASE_FRAMES;
    in->flags_bus = AU_BUS_VOICE;
}

u32 ult_audio_export_bank(UltAudio *a, const char *path, AuExportFn fn, void *user)
{
    if (!a) return 0;
    Bank *b = NULL;
    for (u32 i = 0; i < a->nbanks && !b; i++)
        if (!strcmp(a->bank[i].path, path)) b = &a->bank[i];
    if (!b && bank_try(a, path, true, -1, ~0u)) b = &a->bank[a->nbanks - 1];
    if (!b) return 0;
    const char *base = strrchr(path, '/');
    u32 n = 0;
    for (u32 i = 0; i < b->au.n; i++) {
        const AuPcm *p = b->au.len[i] ? bank_pcm(b, i) : NULL;
        if (!p || !p->frames) continue;
        fn(user, base ? base + 1 : path, b->au.name[i], p);
        n++;
    }
    return n;
}

static void spawn(void *self, FxInst *fi)
{
    UltAudio *a = self;
    switch (fi->ev.kind) {
    case ULT_EV_SE: spawn_se(a, fi); break;
    case ULT_EV_SE_STOP: spawn_stop(a, fi); break;
    case ULT_EV_SE_INHIBIT: spawn_inhibit(a, fi); break;
    case ULT_EV_HIT_SE: spawn_hit(a, fi); break;
    case SM_EV_NARRATE: spawn_narrate(a, fi); break;
    default: break;
    }
}

static Stop *stop_of(UltAudio *a, u32 cause)
{
    for (u32 i = 0; i < MAX_STOPS; i++)
        if (a->stop[i].active && a->stop[i].cause == cause) return &a->stop[i];
    return NULL;
}

static void cancel(void *self, FxInst *fi)
{
    UltAudio *a = self;
    if (!fi->user) return;
    if (fi->ev.kind == ULT_EV_SE || fi->ev.kind == ULT_EV_HIT_SE || fi->ev.kind == SM_EV_NARRATE) {   // a mispredicted sound: 2 ms out
        for (u32 i = 0; i < MAX_INST; i++) {
            Inst *in = &a->inst[i];
            if (!in->active || in->cause != fi->user) continue;
            au_voice_cancel(a->mix, in->voice);
            in->active = 0;
        }
    } else if (fi->ev.kind == ULT_EV_SE_STOP) {   // a mispredicted stop: its sounds come back
        Stop *st = stop_of(a, fi->user);
        if (!st) return;
        for (u32 k = 0; k < st->n; k++) {
            Inst *in = &a->inst[st->inst[k]];
            if (!in->active || !in->ducked || in->cause != st->icause[k]) continue;
            in->ducked--;
            au_voice_duck(a->mix, in->voice, false);
        }
        st->active = 0;
    } else if (fi->ev.kind == ULT_EV_SE_INHIBIT) {
        for (u32 i = 0; i < MAX_INHIBIT; i++)
            if (a->inhibit[i].active && a->inhibit[i].cause == fi->user) a->inhibit[i].active = 0;
    }
}

static void final(void *self, FxInst *fi)
{
    UltAudio *a = self;
    if (fi->ev.kind != ULT_EV_SE_STOP || !fi->user) return;
    Stop *st = stop_of(a, fi->user);
    if (!st) return;
    for (u32 k = 0; k < st->n; k++) {
        Inst *in = &a->inst[st->inst[k]];
        if (!in->active || in->cause != st->icause[k]) continue;
        if (sfx_log() && au_voice_alive(a->mix, in->voice))
            fprintf(stderr, "sfx: tick %llu ent %d stopped %s (stop flags 0x%x, started tick %llu, flags 0x%x%s)\n", (unsigned long long)fi->tick, in->owner, inst_name(a, in->label),
                    fi->ev.args[2], (unsigned long long)in->key_tick, in->flags, in->loops ? " loop" : "");
        au_voice_duck(a->mix, in->voice, false);
        au_voice_release(a->mix, in->voice, in->release);
        in->active = 0;
    }
    st->active = 0;
}

static void destroy(void *self) { ult_audio_destroy(self); }

// The song for its loudness measure (au_musnorm.h): a fresh Opus reader over the caller's copy of the
// .nus3audio (it loops: the measure's length cap ends it).
typedef struct Measure {
    UltOpusStream *s;
} Measure;

static u32 measure_read(void *user, s16 *out, u32 frames) { return ult_opus_read(((Measure *)user)->s, out, frames); }

static void *measure_open(const u8 *b, size_t n, AuStream *st)
{
    UltNus3Audio au;
    if (n > 0xFFFFFFFFu || !ult_nus3audio_parse(b, (u32)n, &au)) return NULL;
    UltOpusStream *s = au.n ? ult_opus_open(b + au.off[0], au.len[0]) : NULL;
    ult_nus3audio_free(&au);
    Measure *m = s ? calloc(1, sizeof *m) : NULL;
    if (!m) {
        if (s) ult_opus_close(s);
        return NULL;
    }
    m->s = s;
    *st = (AuStream){ m, ult_opus_rate(s), measure_read };
    return m;
}

static void measure_close(void *h)
{
    Measure *m = h;
    ult_opus_close(m->s);
    free(m);
}

static bool music(void *self, AuMusicSource *out)
{
    UltAudio *a = self;
    if (!a->opus || !a->song_file || !a->mix->music_on || a->mix->music.user != a) return false;
    *out = (AuMusicSource){ "ultimate", a->song, a->song_source, a->song_file, a->song_size, a->mix->music_vol,
                            measure_open, measure_close };
    return true;
}

static bool cue_song(void *self, const char *song) { return ult_audio_play_song(self, song); }

// --- the stage's own sounds (ult_audio_stage.h; research/ultimate/stage_exe.md section 10) ---------------------------------------

#define LEVEL_STAGE 0.25F   // a 0 dB stage tone (x the tone's volume in the bank), capped at a 0 dB fighter tone's LEVEL_SE

// The pan of a point (the stage game's units) seen from the frontend's camera: on the view's axis at the distance that frames hy
// with its field of view, the fighters' plane at z = 0. Stage sounds sit far behind the stage (Final Destination's thunder at
// z -25000 .. -34000), so the perspective divide matters. The game's 3D panning and distance attenuation (the tone's ranges in the
// nus3bank) are not read: divergence ult.audio.stage-3d.
static f32 stage_pan(const AuView *v, const f32 p[3])
{
    if (!v || !v->valid || v->hx <= 0.0F || v->tan_half_fovy <= 0.0F) return 0.5F;
    const f32 dist = v->hy / v->tan_half_fovy, depth = dist - p[2];
    if (depth <= 1.0F) return 0.5F;
    f32 x = (p[0] - v->cx) * dist / (depth * v->hx);
    x = x < -1.0F ? -1.0F : x > 1.0F ? 1.0F : x;
    return 0.5F + 0.5F * POS_WEIGHT * x;
}

// t: the tick in the sound's first-cycle copy (its position)
static u32 stage_start(UltAudio *a, u32 i, s32 t, const AuView *v)
{
    const UltStageSound *e = &a->ss->s[i];
    Bank *b;
    u32 idx;
    if (!find_label(a, e->label, &b, &idx)) return 0;
    const AuPcm *p = bank_pcm(b, idx);
    if (!p) return 0;
    f32 pos[3];
    const f32 pan = ult_stage_snd_pos(a->ss, e, t, pos) ? stage_pan(v, pos) : 0.5F;
    // on the music bus: the stage's background sounds (Final Destination's hum and thunder) follow the MUSIC volume, so
    // muting the music silences them too
    AuVoiceDesc d = { p, a->ss_level[i], pan, 1.0F, AU_BUS_MUSIC, (u8)(e->kind == ULT_SSND_LOOP ? 2 : 1), -1, 0.0F, 0, 0, 0 };
    AuCause cz;
    au_cause_hint(&cz, &kUltLabels, AU_LABEL_STAGE, (u32)e->label);
    au_label_apply(&d, &cz, inst_name(a, e->label));
    return au_voice_start(a->mix, &d);
}

static void stage_stop_all(UltAudio *a)
{
    for (u32 i = 0; i < ULT_SSND_MAX; i++)
        if (a->ss_voice[i]) au_voice_release(a->mix, a->ss_voice[i], RELEASE_FRAMES), a->ss_voice[i] = 0;
}

// Floor division (ticks before cycle0 are in cycle -1).
static s32 fdiv(s32 a, s32 b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

// Once per frame with the World's tick: the one-shots that key on in (last, tick], the loops whose window the tick enters (all those
// it is inside on a resync: the first frame, a tick that went back), the loops' key-offs and their pan. A sound's copies repeat every
// period from the first cycle (k >= 0); the first cycle's ticks before the match are not played (the first world starts inside its clip).
static void stage(void *self, s32 tick, const AuView *v)
{
    UltAudio *a = self;
    if (!a || !a->ss) return;
    if (tick < 0) {   // the match is over: the game's stage stops every sound it plays (its object's teardown)
        stage_stop_all(a);
        a->ss_sync = false;
        return;
    }
    const UltStageSnd *s = a->ss;
    const s32 P = s->period ? (s32)s->period : 0x40000000;   // (no world cycle: one copy)
    for (u32 i = 0; i < s->n; i++)   // key-offs
        if (a->ss_voice[i] && (tick >= a->ss_off[i] || !au_voice_alive(a->mix, a->ss_voice[i]))) {
            au_voice_release(a->mix, a->ss_voice[i], RELEASE_FRAMES);   // (the game stops at once: fade 0)
            a->ss_voice[i] = 0;
        }
    const bool sync = !a->ss_sync || tick < a->ss_last;
    if (sync) stage_stop_all(a);
    for (u32 i = 0; i < s->n; i++) {
        const UltStageSound *e = &s->s[i];
        const s32 len = e->off - e->on;
        if (sync) {   // the loops the tick is inside (a window can outlast its cycle: the copy before too)
            if (e->kind != ULT_SSND_LOOP) continue;
            for (s32 k = fdiv(tick - e->on, P); k >= 0 && k >= fdiv(tick - e->on, P) - 1; k--) {
                if ((e->cycles == 1 && k != 0) || (e->cycles == 2 && k == 0)) continue;
                const s32 on = ult_stage_snd_at(s, e->on, k);
                if (tick >= on && tick < on + len && !a->ss_voice[i] && (a->ss_voice[i] = stage_start(a, i, tick - k * P, v))) a->ss_off[i] = on + len;
            }
            continue;
        }
        for (s32 k = fdiv(a->ss_last - e->on, P) + 1; k <= fdiv(tick - e->on, P); k++) {   // copies keying on in (last, tick]
            if (k < 0 || (e->cycles == 1 && k != 0) || (e->cycles == 2 && k == 0)) continue;
            const s32 on = ult_stage_snd_at(s, e->on, k);
            if (e->kind == ULT_SSND_LOOP) {
                if (a->ss_voice[i]) au_voice_release(a->mix, a->ss_voice[i], RELEASE_FRAMES);
                if ((a->ss_voice[i] = stage_start(a, i, on - k * P, v))) a->ss_off[i] = on + len;
            } else {
                (void)stage_start(a, i, on - k * P, v);
            }
        }
    }
    for (u32 i = 0; i < s->n; i++) {   // a loop follows its bone
        AuVoice *vo = a->ss_voice[i] ? au_voice_get(a->mix, a->ss_voice[i]) : NULL;
        f32 pos[3];
        if (vo && s->s[i].pos3d && ult_stage_snd_pos(s, &s->s[i], tick - (a->ss_off[i] - s->s[i].off), pos)) vo->pan = stage_pan(v, pos);
    }
    a->ss_last = tick;
    a->ss_sync = true;
}

// The stage sounds' schedule and levels, the stage's bank (tone volumes from its .nus3bank)
static void stage_setup(UltAudio *a, const char *stage_id)
{
    UltStageSnd *s = calloc(1, sizeof *s);
    if (!s || !ult_stage_snd_load(stage_id, s)) {
        free(s);
        return;
    }
    bank_load(a, s->bank, false, -1, 0);
    u64 th[64];
    f32 db[64];
    u32 nt = 0, n = 0;
    char p[128];
    snprintf(p, sizeof p, "%s.nus3bank", s->bank);
    u8 *nb = read_file(a, p, &n);
    if (nb) nt = ult_nus3bank_volumes(nb, n, th, db, 64);
    free(nb);
    for (u32 i = 0; i < s->n; i++) {
        f32 g = LEVEL_STAGE;
        for (u32 k = 0; k < nt; k++)
            if (th[k] == s->s[i].label && isfinite(db[k]) && db[k] > -60.0F && db[k] < 24.0F) g = LEVEL_STAGE * powf(10.0F, db[k] / 20.0F);
        a->ss_level[i] = g > LEVEL_SE ? LEVEL_SE : g;   // (none over a fighter's: the game's distance attenuation isn't read, divergence ult.audio.stage-3d)
    }
    a->ss = s;
}

AuGame ult_audio_game(UltAudio *a)
{
    AuGame g = { a, want, spawn, cancel, final, destroy, music, cue_song, NULL, stage };
    return g;
}

u32 ult_audio_live_loops(UltAudio *a, FILE *f)
{
    u32 n = 0;
    for (u32 i = 0; a && i < MAX_INST; i++) {
        const Inst *in = &a->inst[i];
        if (!in->active || !in->loops || !au_voice_alive(a->mix, in->voice)) continue;
        n++;
        if (f) fprintf(f, "loop playing: %s owner %d since tick %llu%s\n", inst_name(a, in->label), in->owner, (unsigned long long)in->key_tick,
                       in->flags & USE_F_STATUS ? " (status sound)" : "");
    }
    return n;
}

s32 ult_audio_active(const UltAudio *a)
{
    s32 n = 0;
    for (u32 i = 0; a && i < MAX_INST; i++) n += a->inst[i].active && au_voice_alive(a->mix, a->inst[i].voice);
    return n;
}

// --- setup --------------------------------------------------------------------------------------------------

// The files for a setup: banks (without extension; a fighter's for its costume, bank_load) and sequences.
typedef struct Files {
    char bank[MAX_BANKS][96];
    bool voice[MAX_BANKS];
    s32 kind[MAX_BANKS], costume[MAX_BANKS];
    u32 nbank;
    char seq[AU_SETUP_FIGHTERS + 1][96];
    u32 nseq;
} Files;

static void setup_files(const AuSetup *s, Files *f)
{
    memset(f, 0, sizeof *f);
    for (s32 i = 0; s && i < s->nfighters && i < AU_SETUP_FIGHTERS && f->nbank + 3 <= MAX_BANKS; i++) {
        s32 k = s->fighter_kinds[i], c = s->fighter_costumes[i];
        if (k < 0 || k >= ULT_NKINDS) continue;
        const char *nm = kUltKindNames[k];
        for (u32 v = 0; v < 2; v++) {
            snprintf(f->bank[f->nbank], 96, v ? "sound/bank/fighter_voice/vc_%s" : "sound/bank/fighter/se_%s", nm);
            f->voice[f->nbank] = v != 0;
            f->kind[f->nbank] = k;
            f->costume[f->nbank++] = c;
        }
        bool seen = false;
        for (s32 j = 0; j < i; j++) seen |= s->fighter_kinds[j] == k;
        if (!seen) snprintf(f->seq[f->nseq++], 96, "sound/sequence/fighter/%s.sqb", nm);
    }
    // the Pokemon Trainer's banks with his Pokemon (the costume's own: the female Trainer's voice is vc_ptrainer_c01 ...): the change's ball sounds, ult_sound_ptrainer
    for (s32 i = 0; s && i < s->nfighters && i < AU_SETUP_FIGHTERS && f->nbank + 4 <= MAX_BANKS; i++) {
        const s32 k = s->fighter_kinds[i];
        if (k < 0 || k >= ULT_NKINDS || (strcmp(kUltKindNames[k], "pzenigame") && strcmp(kUltKindNames[k], "pfushigisou") && strcmp(kUltKindNames[k], "plizardon"))) continue;
        for (u32 v = 0; v < 2; v++) {
            snprintf(f->bank[f->nbank], 96, v ? "sound/bank/fighter_voice/vc_ptrainer" : "sound/bank/fighter/se_ptrainer");
            f->voice[f->nbank] = v != 0;
            f->kind[f->nbank] = k;
            f->costume[f->nbank++] = s->fighter_costumes[i];
        }
        break;
    }
    snprintf(f->bank[f->nbank], 96, "sound/bank/common/se_common");
    f->kind[f->nbank] = -1;
    f->voice[f->nbank++] = false;
    // the items' bank (se_item_*: the throw's se_item_item_throw, the banana's slip and landing, the vanish): never loaded before, so none of them played (the player's peach note 3)
    if (f->nbank < MAX_BANKS) {
        snprintf(f->bank[f->nbank], 96, "sound/bank/item/se_item");
        f->kind[f->nbank] = -1;
        f->voice[f->nbank++] = false;
    }
    if (s && s->music && f->nbank < MAX_BANKS) {   // the narrator, for an Ultimate stage's countdown and end calls
        snprintf(f->bank[f->nbank], 96, "%s", ULT_NARRATION_BANK);
        f->kind[f->nbank] = -1;
        f->voice[f->nbank++] = true;
    }
    snprintf(f->seq[f->nseq++], 96, "sound/sequence/fighter/common.sqb");
}

static const struct AuPolicy kPolicy = { 64, au_policy_lowest };

bool ult_audio_prefetch(const AuSetup *setup)
{
    const UltGame *g = ult_loader();
    if (!g || !g->fs) return false;
    Files f;
    setup_files(setup, &f);
    enum { MAXP = 3 * 2 * (MAX_BANKS + 1) + 3 * AU_SETUP_FIGHTERS + AU_SETUP_FIGHTERS + 4 };
    char (*paths)[128] = malloc(sizeof(char[MAXP][128]));   // (the app's sound thread and the victory extraction may both prefetch)
    if (!paths) return false;
    const char *list[MAXP];
    u32 n = 0;
    static const char *const kExt[3] = { "nus3audio", "tonelabel", "nus3bank" };
    UltStageSnd *ss = NULL;
    if (setup && setup->music && setup->stage_name && (ss = calloc(1, sizeof *ss))) {
        sm_lock(SM_GAME_ULTIMATE);   // (the stage's schedule reads the game)
        if (!ult_stage_snd_load(setup->stage_name, ss)) free(ss), ss = NULL;
        sm_unlock(SM_GAME_ULTIMATE);
    }
    for (u32 i = 0; i < f.nbank + (ss ? 1u : 0u); i++) {
        const char *base = i < f.nbank ? f.bank[i] : ss->bank;
        for (u32 v = 0; v < 2; v++) {   // (bank_load's candidates: the costume's own bank, then the fighter's)
            if (v == 0 && (i >= f.nbank || f.kind[i] < 0)) continue;
            for (u32 e = 0; e < 3 && n + 1 < MAXP; e++) {
                if (v == 0) snprintf(paths[n], sizeof paths[n], "%s_c%02d.%s", base, (int)(f.costume[i] >= 0 && f.costume[i] < 100 ? f.costume[i] : 0), kExt[e]);
                else snprintf(paths[n], sizeof paths[n], "%s.%s", base, kExt[e]);
                list[n] = paths[n], n++;
            }
        }
    }
    free(ss);
    // the narrator's name banks of the match's fighters (the results screen's "name" call; loaded at the build, ult_audio_create)
    for (s32 i = 0; setup && i < setup->nfighters && i < AU_SETUP_FIGHTERS; i++) {
        const char *bank, *label;
        if (!ult_audio_name_label(setup->fighter_kinds[i], &bank, &label)) continue;
        for (u32 e = 0; e < 3 && n + 1 < MAXP; e++) {
            char one[128];
            snprintf(one, sizeof one, "%s.%s", bank, kExt[e]);
            bool dup = false;
            for (u32 k = 0; k < n && !dup; k++) dup = !strcmp(paths[k], one);
            if (!dup) snprintf(paths[n], sizeof paths[n], "%s", one), list[n] = paths[n], n++;
        }
    }
    for (u32 i = 0; i < f.nseq && n + 1 < MAXP; i++) snprintf(paths[n], sizeof paths[n], "%s", f.seq[i]), list[n] = paths[n], n++;
    if (setup && setup->music && setup->stage_name) {
        snprintf(paths[n], sizeof paths[n], "ui/param/database/ui_stage_db.prc"), list[n] = paths[n], n++;
        snprintf(paths[n], sizeof paths[n], "ui/param/database/ui_bgm_db.prc"), list[n] = paths[n], n++;
    }
    ult_fs_fetch_aside(g->fs, list, n, SM_GAME_ULTIMATE);   // (the ultx runs without the game's lock: its other readers go on)
    if (setup && setup->music && setup->stage_name) {   // the song: its stream's name is read from the tables just fetched
        UltAudio *tmp = calloc(1, sizeof *tmp);   // (song_by_id and stage_song read through its loader only)
        const UltStageDef *def = ult_stage_def(setup->stage_name);
        char song[96], path[160];
        if (tmp) tmp->fs = g->fs;
        if (tmp && (setup->song ? song_by_id(tmp, setup->song, song, sizeof song) : def && stage_song(tmp, def->ui ? def->ui : def->folder, song, sizeof song))) {
            snprintf(path, sizeof path, "stream:/sound/bgm/bgm_%s.nus3audio", song);
            const char *one[1] = { path };
            ult_fs_fetch_aside(g->fs, one, 1, SM_GAME_ULTIMATE);
        }
        free(tmp);
    }
    {   // the songs it may play later (the results screen's jingles and theme): their streams, one ultx run
        char (*sp)[160] = calloc(AU_SETUP_SONGS, sizeof *sp);
        const char *sl[AU_SETUP_SONGS];
        u32 ns = 0;
        for (u32 i = 0; sp && setup && i < AU_SETUP_SONGS && setup->songs_ahead[i]; i++)
            if (setup->songs_ahead[i][0]) snprintf(sp[ns], sizeof sp[ns], "stream:/sound/bgm/bgm_%s.nus3audio", setup->songs_ahead[i]), sl[ns] = sp[ns], ns++;
        if (ns) ult_fs_fetch_aside(g->fs, sl, ns, SM_GAME_ULTIMATE);
        free(sp);
    }
    free(paths);
    return true;
}

UltAudio *ult_audio_create(AuMixer *mix, const AuSetup *setup)
{
    const UltGame *g = ult_loader();
    if (!g || !g->fs) {
        fprintf(stderr, "ultimate audio: the game isn't open; Ultimate plays silent\n");
        return NULL;
    }
    UltAudio *a = calloc(1, sizeof *a);
    a->mix = mix;
    a->fs = g->fs;
    Files f;
    setup_files(setup, &f);
    if (setup) a->who = setup->who, a->who_user = setup->who_user;
    a->play_local = setup && setup->play_local;
    a->building = true;
    for (u32 i = 0; i < f.nbank; i++) bank_load(a, f.bank[i], f.voice[i], f.kind[i], f.costume[i]);
    for (u32 i = 0; i < f.nseq; i++) seq_load(a, f.seq[i]);
    if (!a->nbanks) {
        fprintf(stderr, "ultimate audio: no sound banks; Ultimate plays silent\n");
        free(a->seq);
        free(a);
        return NULL;
    }
    // the narrator's name banks of the match's fighters, read now: the results screen's "name" call used to read (and extract) its
    // bank in the step that emitted it (1.2 s on the PC, the victory screen's longest frame)
    for (s32 i = 0; setup && i < setup->nfighters && i < AU_SETUP_FIGHTERS; i++) {
        const char *bank, *label;
        if (ult_audio_name_label(setup->fighter_kinds[i], &bank, &label)) (void)bank_need(a, bank);
    }
    au_mix_set_policy(mix, &kPolicy);
    if (setup && setup->music && setup->stage_name) stage_setup(a, setup->stage_name);
    if (setup && setup->music && setup->stage_name) {
        const UltStageDef *def = ult_stage_def(setup->stage_name);
        char song[96];
        if (setup->song) {
            if (song_by_id(a, setup->song, song, sizeof song)) play_song(a, song);
        } else if (def && stage_song(a, def->ui ? def->ui : def->folder, song, sizeof song))
            play_song(a, song);
    }
    a->building = false;
    return a;
}

void ult_audio_destroy(UltAudio *a)
{
    if (!a) return;
    if (a->mix) {
        au_voice_kill_all(a->mix);   // their PCM is ours
        if (a->opus) {
            a->mix->music.read = NULL;   // and so is the stream's
            a->mix->music_on = false;
        }
    }
    for (u32 i = 0; i < a->nbanks; i++) {
        Bank *b = &a->bank[i];
        for (u32 k = 0; k < b->au.n; k++) free(b->pcm_data[k]);
        free(b->pcm);
        free(b->pcm_data);
        free(b->pcm_state);
        ult_nus3audio_free(&b->au);
        ult_tonelabel_free(&b->tl);
        ult_tonetree_free(&b->tree);
        free(b->tp);
        free(b->file);
        free(b->labels);
    }
    ult_opus_close(a->opus);
    free(a->ss);
    free(a->song_file);
    free(a->seq);
    free(a);
}
