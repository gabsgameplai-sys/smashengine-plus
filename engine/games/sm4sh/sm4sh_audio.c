// sm4sh_audio.c — Smash 4's sound, presentation side (see sm4sh_audio.h). Not sim code: it runs on the
// frontend's thread between frames and never touches a World.
#include "sm4sh_audio.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "au_idsp.h"
#include "sm4sh_audio_data.h"
#include "sm4sh_audio_music.h"
#include "sm4sh_costume.h"
#include "sm4sh_fighters.h"
#include "sm4sh_fs.h"
#include "sm4sh_game.h"
#include "sm4sh_sound.h"
#include "sm_cache.h"
#include "sm_lock.h"
#include "au_label.h"

// --- the sounds' labels (au_label.h) ------------------------------------------------------------------------------------------
// The statuses (sm4sh_game.h's S4ST_*: the MSC's status ids) as shared groups. The fighters' own statuses start at 0x152 (the first
// special, sm4sh_art_pacman.c); the Final Smash's aren't told apart (their sounds' names say "final").
static u8 s4_label_group(s32 st)
{
    if (st >= 0x152) return AU_GRP_SPECIAL;
    switch (st) {
    case S4ST_APPEAL: return AU_GRP_TAUNT;
    case S4ST_ENTRY: return AU_GRP_ENTRY;
    case S4ST_DEAD: return AU_GRP_DEAD;
    case S4ST_ATTACK_S4_HOLD: case S4ST_ATTACK_LW4_HOLD: case S4ST_ATTACK_HI4_HOLD: case S4ST_ITEM_SWING_S4_HOLD: return AU_GRP_CHARGE;
    case S4ST_ATTACK_S4_START: case S4ST_ATTACK_S4: case S4ST_ATTACK_LW4_START: case S4ST_ATTACK_LW4: case S4ST_ATTACK_HI4_START: case S4ST_ATTACK_HI4:
        return AU_GRP_SMASH;
    case S4ST_GUARD_DAMAGE: return AU_GRP_GUARD_HIT;
    case S4ST_DOWN_ATTACK: case S4ST_CLIFF_ATTACK: case S4ST_SLIP_ATTACK: return AU_GRP_ATTACK;
    default: break;
    }
    if (st >= 0x1 && st <= 0x9) return AU_GRP_MOVE;
    if (st >= S4ST_JUMP_SQUAT && st <= S4ST_FLY) return AU_GRP_JUMP;
    if (st >= S4ST_LANDING && st <= S4ST_LANDING_FALL_SPECIAL) return AU_GRP_LAND;
    if (st >= S4ST_GUARD_ON && st <= S4ST_GUARD_OFF) return AU_GRP_GUARD;
    if (st >= S4ST_ESCAPE && st <= S4ST_ESCAPE_AIR) return AU_GRP_DODGE;
    if (st >= S4ST_ATTACK && st <= S4ST_ATTACK_AIR) return AU_GRP_ATTACK;
    if ((st >= S4ST_CATCH && st <= S4ST_THROW) || st == S4ST_THROW_KIRBY) return AU_GRP_THROW;
    if (st >= S4ST_CAPTURE_PULLED && st <= S4ST_DOWN_DAMAGE) return AU_GRP_DAMAGE;
    if (st >= S4ST_SHIELD_BREAK_FLY && st <= S4ST_FURAFURA_END) return AU_GRP_SHIELD_BREAK;
    if (st >= S4ST_CLIFF_CATCH_MOVE && st <= S4ST_CLIFF_JUMP3) return AU_GRP_LEDGE;
    if (st >= S4ST_ITEM_LIGHT_PICKUP && st <= S4ST_ITEM_SHOOT_LAST) return AU_GRP_ITEM;
    return AU_GRP_NONE;
}

// The hit sound's SFX type (sm4sh_audio_hit_sound: Ultimate's COLLISION_SOUND_ATTR_* numbering, claim sm4sh.audio.hit-se)
static u8 s4_label_hit_element(s32 t)
{
    switch (t) {
    case 3: return AU_EL_SLASH;
    case 7: return AU_EL_ELECTRIC;
    case 8: return AU_EL_FIRE;
    case 9: return AU_EL_WATER;
    case 0xA: return AU_EL_GRASS;
    case 0xB: return AU_EL_EXPLOSIVE;
    case 0x10: return AU_EL_MAGIC;
    default: return t > 0 ? AU_EL_PHYSICAL : AU_EL_NONE;
    }
}

// A hitbox's element (Brawl's numbering: 2 slash, 3 electric, 4 freezing, 5 fire, 14 flower, 17 grass, 18 water, 19 darkness, 21 aura;
// sm4sh_vfx.c's dmg_script reads 3, 5, 19, 21), else its sound type (Hitbox.sound: level | type << 8)
static u8 s4_label_element(u32 el, u32 sound, u32 game)
{
    (void)game;
    switch (el) {
    case 2: return AU_EL_SLASH;
    case 3: return AU_EL_ELECTRIC;
    case 4: return AU_EL_ICE;
    case 5: return AU_EL_FIRE;
    case 14: case 17: return AU_EL_GRASS;
    case 18: return AU_EL_WATER;
    case 19: case 21: return AU_EL_MAGIC;
    default: return s4_label_hit_element((s32)((sound >> 8) & 0xFF));
    }
}

static const AuLabelMap kS4Labels = { "sm4sh", SM_GAME_SM4SH, s4_label_group, s4_label_element, s4_label_hit_element, -9.1F };

#define MAX_BANKS 28   // (the common bank, the two item banks, each fighter's se / vc and costume banks)
#define MAX_KINDS 8
#define MAX_INST 96
#define MAX_STOPS 64
#define MAX_INHIBIT 64
#define RELEASE_FRAMES (AU_RATE / 40)   // a stop's key-off: 25 ms (the nus3 release isn't read)
#define LEVEL 0.80F                     // under the TONE volume (dB)
#define POS_WEIGHT 0.5F
#define COMMON_BANK 2000u               // snd_se_joucyu: soundlabeltable's slot 0
#define NONE 0xFFFFFFFFu

typedef struct Bank {
    char path[128];
    u8 *file;
    u32 size;
    Sm4shBank bk;
    bool voice;
    s32 kind;                // the fighter whose folder it's from (-1 the common bank)
    s32 variant;             // a costume's bank (<file>_c<NN>): NN, else 0
    u32 replaces;            // a costume's bank: the id of the fighter's bank it stands in for
    AuPcm *pcm;
    s16 **pcm_data;
    u8 *pcm_state;           // 0 not tried, 1 ok, 2 absent
} Bank;

typedef struct Inst {
    u8 active, ducked, bus;
    u32 voice, cause;
    s32 owner;
    u64 key_tick;
    u32 key_seq;
    u32 id, asked, flags;
    u8 loops;
    const char *name;        // the tone's (SM_SFX_LOG)
    const u8 *stream;        // the tone's recording in its bank (two tones can share one)
    f32 cents;               // the tone's pitch (claim sm4sh.audio.tone-pitch)
} Inst;

typedef struct Stop {
    u8 active;
    u32 cause;
    u16 n;
    u16 inst[MAX_INST];
} Stop;

typedef struct Inhibit {
    u8 active;
    u32 cause;
    s32 owner;
    u32 id;
    u64 until;
} Inhibit;

struct Sm4shAudio {
    AuMixer *mix;
    AuCause cause;                     // the sound being started (au_label.h): set by each spawn before start()
    Sm4shFs *fs;
    Sm4shLabelTable lt;
    Bank bank[MAX_BANKS];
    u32 nbanks;
    struct { s32 kind; u32 file; Sm4shSeq *seq; u32 n; } seqs[MAX_KINDS];
    u32 nseqs;
    Inst inst[MAX_INST];
    Stop stop[MAX_STOPS];
    Inhibit inhibit[MAX_INHIBIT];
    u32 next_cause;
    Sm4shMusic *music;
    bool (*who)(void *user, s32 entity, s32 *kind, s32 *costume);   // AuSetup's
    void *who_user;
    s32 kind_costume[SM4SH_NKINDS_V117];   // a kind's first costume in the setup (no `who`)
    s32 call_bank;                     // the narrator's bank (a Smash 4 stage's), -1 none
    u32 call_tone[SM_CALL_COUNT];      // its tone for each SmCall, NONE none
};

#define SM4SH_NARRATION_BANK "sound/se/snd_se_narration_common.nus3bank"
// the results' "the winner is..." (also Ultimate's, by the app's choice: the same narrator; audio.c route)
#define SM4SH_NARRATION_MENU_BANK "sound/se/snd_se_narration_menu.nus3bank"
#define SM4SH_WINNER_IS_TONE "snd_se_menu_Narration_WinnerIs"
// The narrator's tones by SmCall (sm_start.h), in snd_se_narration_common
static const char *const kSm4shCallTones[SM_CALL_COUNT] = {
    [SM_CALL_READY] = "snd_se_narration_Ready",   [SM_CALL_3] = "snd_se_narration_three",
    [SM_CALL_2] = "snd_se_narration_two",         [SM_CALL_1] = "snd_se_narration_one",
    [SM_CALL_GO] = "snd_se_narration_Go",         [SM_CALL_GAME] = "snd_se_narration_Gameset",
    [SM_CALL_TIME] = "snd_se_narration_Timeup",   [SM_CALL_SUDDEN_DEATH] = "snd_se_narration_SuddenDeath",
};
static void narrator_load(Sm4shAudio *a);

// --- data ---------------------------------------------------------------------------------------------------

static bool build_file(void *user, SmWriter *out, char *err, size_t errlen)
{
    const char *path = user;
    Sm4shFs *fs = sm4sh_loader_fs();
    u32 size = 0;
    sm_lock(SM_GAME_SM4SH);   // the archive is the importers' too (sm_lock.h)
    u8 *b = fs ? sm4sh_fs_read(fs, path, &size) : NULL;
    sm_unlock(SM_GAME_SM4SH);
    if (!b) {
        snprintf(err, errlen, "%s not in the archive", path);
        return false;
    }
    sm_put_bytes(out, b, size);
    free(b);
    return true;
}

// A file of the archive through the import cache (<root>/sm4sh/sound/): the file as the archive has it.
static u8 *load(const char *path, u32 *size)
{
    SmCacheKey k = { "sm4sh", "sound", path, sm4sh_source(), 1 };
    u8 *b = NULL;
    size_t n = 0;
    char err[160];
    if (!sm_cache_get_or_build(&k, build_file, (void *)path, &b, &n, NULL, err, sizeof err)) return NULL;
    *size = (u32)n;
    return b;
}

// A costume's bank's number: "..._c<NN>.nus3bank" -> NN, else 0.
static s32 path_variant(const char *path)
{
    size_t n = strlen(path);
    if (n < 14 || strcmp(path + n - 9, ".nus3bank")) return 0;
    const char *c = path + n - 13;   // "_cNN.nus3bank"
    if (c[0] != '_' || c[1] != 'c' || c[2] < '0' || c[2] > '9' || c[3] < '0' || c[3] > '9') return 0;
    return (c[2] - '0') * 10 + (c[3] - '0');
}

static void bank_load(Sm4shAudio *a, const char *path, s32 kind)
{
    if (a->nbanks == MAX_BANKS) return;
    for (u32 i = 0; i < a->nbanks; i++)
        if (!strcmp(a->bank[i].path, path)) return;
    Bank *b = &a->bank[a->nbanks];
    memset(b, 0, sizeof *b);
    b->kind = kind;
    b->variant = path_variant(path);
    snprintf(b->path, sizeof b->path, "%s", path);
    b->file = load(path, &b->size);
    if (!b->file || !sm4sh_nus3bank_parse(b->file, b->size, &b->bk)) {
        fprintf(stderr, "sm4sh audio: no %s (its sounds stay silent)\n", path);
        free(b->file);
        return;
    }
    b->voice = !strncmp(b->bk.name, "snd_vc_", 7);
    b->pcm = calloc(b->bk.ntones + 1, sizeof *b->pcm);
    b->pcm_data = calloc(b->bk.ntones + 1, sizeof *b->pcm_data);
    b->pcm_state = calloc(b->bk.ntones + 1, 1);
    a->nbanks++;
}

static Bank *bank_of(Sm4shAudio *a, u32 id)
{
    for (u32 i = 0; i < a->nbanks; i++)
        if (a->bank[i].bk.id == id) return &a->bank[i];
    return NULL;
}

static const AuPcm *bank_pcm(Bank *b, u32 t)
{
    if (t >= b->bk.ntones) return NULL;
    if (b->pcm_state[t]) return b->pcm_state[t] == 1 ? &b->pcm[t] : NULL;
    b->pcm_state[t] = 2;
    const Sm4shTone *tn = &b->bk.tone[t];
    AuIdsp h;
    if (!tn->size || !au_idsp_parse(b->file + tn->off, tn->size, &h)) return NULL;
    u32 frames, ch;
    s16 *pcm = au_idsp_decode_all(&h, &frames, &ch);
    if (!pcm) return NULL;
    b->pcm_data[t] = pcm;
    // (a tone flagged once plays its wave through, loop points or not: claim sm4sh.audio.tone-once)
    bool loop = h.loop && !tn->once;
    u32 ls = loop && h.loop_start < frames ? h.loop_start : 0;
    b->pcm[t] = (AuPcm){ pcm, frames, h.rate, (u8)ch, (u8)(loop ? 1 : 0), ls };
    b->pcm_state[t] = 1;
    return &b->pcm[t];
}

// ref: a costume's own banks, fighter/<name>/sound/snd_{se,vc}_<Name>[_common]_c<NN>.nus3bank, stand in
// for the fighter's (the same tones, their own recordings; Bowser Jr.'s have their own bank ids): the
// male Wii Fit Trainer, the female Robin and Corrin, Cloud's Advent Children costumes on the odd
// costumes (c01); Bayonetta's Bayonetta 1 costumes 4-7 (c01); Little Mac's wireframe costumes 8-15
// (c01); each Koopaling (costume k: c0k). Which costume takes which bank is read off the model folders
// (the costumes' bodies alternate, or change at 4 or 8, as the banks do), not the game's code: claim
// sm4sh.audio.costume-bank. 0: the fighter's own banks.
s32 sm4sh_audio_costume_variant(s32 kind, s32 costume)
{
    const char *nm = kind >= 0 && kind < SM4SH_NKINDS_V117 ? kSm4shKindNamesV117[kind] : "";
    if (costume <= 0) return 0;
    if (!strcmp(nm, "koopajr")) return costume < 8 ? costume : 0;
    if (!strcmp(nm, "littlemac")) return costume >= 8 ? 1 : 0;
    if (!strcmp(nm, "bayonetta")) return costume >= 4 ? 1 : 0;
    if (!strcmp(nm, "wiifit") || !strcmp(nm, "reflet") || !strcmp(nm, "kamui") || !strcmp(nm, "cloud")) return costume & 1;
    return 0;
}

// An id's bank and tone as a fighter of `kind` (-1: anyone) in `costume` hears it: its costume's bank
// where one stands in for the id's (sm4sh_audio_costume_variant).
static bool resolve_for(Sm4shAudio *a, u32 id, s32 kind, s32 costume, Bank **bank, u32 *tone)
{
    u32 bid, t;
    if (!sm4sh_labeltable_find(&a->lt, id, &bid, &t)) return false;
    Bank *b = bank_of(a, bid);
    s32 v = kind >= 0 ? sm4sh_audio_costume_variant(kind, costume) : 0;
    for (u32 i = 0; v > 0 && i < a->nbanks; i++) {
        Bank *c = &a->bank[i];
        if (c->kind == kind && c->variant == v && c->replaces == bid && t < c->bk.ntones) {
            b = c;
            break;
        }
    }
    if (!b || t >= b->bk.ntones) return false;
    // A tone without a stream of its own is one the bank builds from others (its DTON/GRP layers, not
    // read): Marth's snd_se_Marth_step_migi_s is snd_se_Marth_step_migi_s01..03 by the floor. The first
    // tone named after it with a stream stands in (claim sm4sh.audio.layered-tones).
    // Bayonetta's snd_se_Bayonetta_Step_migi_s is her snd_se_Bayonetta_Step_s01..04 (the foot's name dropped).
    for (u32 pass = 0; pass < 2 && !b->bk.tone[t].size && b->bk.tone[t].name[0]; pass++) {
        char nm[96];
        snprintf(nm, sizeof nm, "%s", b->bk.tone[t].name);
        if (pass == 1) {
            char *f = strstr(nm, "_migi");
            size_t cut = 5;
            if (!f) f = strstr(nm, "_hidari"), cut = 7;
            if (!f) break;
            memmove(f, f + cut, strlen(f + cut) + 1);
        }
        size_t n = strlen(nm);
        for (u32 i = 0; i < b->bk.ntones; i++)
            if (b->bk.tone[i].size && !strncmp(b->bk.tone[i].name, nm, n) && b->bk.tone[i].name[n]) {
                t = i;
                break;
            }
    }
    *bank = b;
    *tone = t;
    return true;
}

const AuPcm *sm4sh_audio_sound(Sm4shAudio *a, u32 id, const char **name) { return sm4sh_audio_sound_for(a, id, -1, 0, name, NULL); }

const AuPcm *sm4sh_audio_sound_for(Sm4shAudio *a, u32 id, s32 kind, s32 costume, const char **name, const char **bank)
{
    Bank *b;
    u32 t;
    if (name) *name = "";
    if (bank) *bank = "";
    if (!a || !resolve_for(a, id, kind, costume, &b, &t)) return NULL;
    if (name) *name = b->bk.tone[t].name;
    if (bank) *bank = b->path;
    return bank_pcm(b, t);
}

u32 sm4sh_audio_seq_pick(const Sm4shAudio *a, s32 kind, u32 id, u32 roll)
{
    if (!(id >> 31)) return id;
    // 0x80000000 | the soundseq file's own index << 16 | the sequence (sm4sh_audio_data.h; claim
    // sm4sh.audio.sound-id); the owner's kind picks among files that share an index (none do)
    if (!a) return NONE;
    u32 file = (id >> 16) & 0x7FFF, nn = id & 0xFFFF;
    const Sm4shSeq *any = NULL;
    for (u32 i = 0; i < a->nseqs; i++)
        if (a->seqs[i].file == file && nn < a->seqs[i].n && a->seqs[i].seq[nn].present) {
            if (a->seqs[i].kind == kind) return sm4sh_seq_pick(&a->seqs[i].seq[nn], roll);
            if (!any) any = &a->seqs[i].seq[nn];
        }
    return any ? sm4sh_seq_pick(any, roll) : NONE;
}

// A tone of any loaded bank by name (soundlabeltable row r, entry k: id r << 16 | k), NONE if absent.
static u32 tone_id_named(const Sm4shAudio *a, const char *name)
{
    for (u32 i = 0; i < a->nbanks; i++) {
        const Bank *b = &a->bank[i];
        for (u32 r = 0; r < a->lt.nrows; r++) {
            if (a->lt.bank[r] != b->bk.id) continue;
            for (u32 k = 0; k < a->lt.n[r]; k++) {
                const u32 t = a->lt.entry[a->lt.first[r] + k];
                if (t < b->bk.ntones && !strcasecmp(b->bk.tone[t].name, name)) return r << 16 | k;
            }
        }
    }
    return NONE;
}

// ref: the common bank's hit sounds (snd_se_common_<kind>_hit_<s|m|l|ll>, fire and bomb without "_hit")
// by the hitbox's SFX type. The numbering is taken to be Ultimate's COLLISION_SOUND_ATTR_* (1 punch,
// 2 kick, 3 cut, 7 electric, 8 fire, 0xB bomb, 0x10 magic; Mario's jab is 1, Marth's 3, Pikachu's kick 2):
// claim sm4sh.audio.hit-se. Another type plays the punch set.
u32 sm4sh_audio_hit_sound(const Sm4shAudio *a, u32 type, u32 level)
{
    static const char *const kLevel[4] = { "s", "m", "l", "ll" };
    // SFX types past the common ones name a fighter's own tone, whatever the level: 42, the Megavitamin's boxes (mariod drcapsule's game
    // scripts), plays snd_se_MarioD_Special_N03 (0x0760002A) on the victim at the hit (sp_mariod_n_hit 425, the Cemu sound log; the 2026-12-28
    // playtest's "the pill plays no hit sound": ours played the punch set). The game's table from type to tone is its code's (not read): each
    // row here is a recording's (claim sm4sh.audio.hit-se-fighter)
    static const struct { u32 type; const char *tone; } kFighterHit[] = {
        { 42, "snd_se_MarioD_Special_N03" },
    };
    for (u32 i = 0; a && i < SM_ARRAY_COUNT(kFighterHit); i++)
        if (kFighterHit[i].type == type) {
            const u32 id = tone_id_named(a, kFighterHit[i].tone);
            if (id != NONE) return id;
        }
    const char *kind = "punch_hit";
    bool has_ll = false;
    switch (type) {
    case S4_HIT_SE_ELEMENT | 5: kind = "fire_%s_Damage"; has_ll = true; break;   // (the element's tone after the hit's: sm4sh_sound_hit)
    case S4_HIT_SE_ELEMENT | 3: kind = "Elec_%s_Damage"; has_ll = true; break;
    case 2: kind = "kick_hit"; break;
    case 3: kind = "sword_hit"; break;
    case 7: kind = "electric_hit"; has_ll = true; break;
    case 8: kind = "fire"; has_ll = true; break;
    case 0xB: kind = "bomb"; has_ll = true; break;
    case 0x10: kind = "magic_hit"; has_ll = true; break;
    default: break;
    }
    if (level > 3) level = 3;
    if (level == 3 && !has_ll) level = 2;
    char name[64];
    if (type & S4_HIT_SE_ELEMENT) {
        char k[32];
        snprintf(k, sizeof k, kind, kLevel[level]);
        snprintf(name, sizeof name, "snd_se_common_%s", k);
    } else
        snprintf(name, sizeof name, "snd_se_common_%s_%s", kind, kLevel[level]);
    if (!a || !a->lt.nrows || a->lt.bank[0] != COMMON_BANK) return NONE;
    Bank *b = bank_of((Sm4shAudio *)a, COMMON_BANK);
    if (!b) return NONE;
    for (u32 k = 0; k < a->lt.n[0]; k++) {
        u32 t = a->lt.entry[a->lt.first[0] + k];
        if (t < b->bk.ntones && !strcasecmp(b->bk.tone[t].name, name)) return k;   // slot 0: id = k
    }
    return NONE;
}

// A tone of the common bank by name (soundlabeltable's slot 0: id = its entry), NONE if absent.
static u32 common_id(const Sm4shAudio *a, const char *name)
{
    if (!a || !a->lt.nrows || a->lt.bank[0] != COMMON_BANK) return NONE;
    Bank *b = bank_of((Sm4shAudio *)a, COMMON_BANK);
    for (u32 k = 0; b && k < a->lt.n[0]; k++) {
        u32 t = a->lt.entry[a->lt.first[0] + k];
        if (t < b->bk.ntones && !strcasecmp(b->bk.tone[t].name, name)) return k;
    }
    return NONE;
}

// The KO voice list's entry n of a fighter (S4_COMMON_KO_VOICE, the MSC's 0x2727 (n)): the sound id of its voice bank's tone named
// <...>_MissFoot01 (0), _MissFoot02 (1), _Damage_hoshikie (2), or as the fighters carried over from Brawl name them, _miss01, _miss02,
// _hoshikie (Pit, Dark Pit, Dedede, Meta Knight; Wii Fit Trainer's _Hoshikie); NONE if it has none (Duck Hunt has no first two). Roy,
// Mewtwo and Bayonetta have no second: their first stands in (an assumption; what the game's list gives them is not recorded). The list itself is the game's code's (not read): the names are the answers the
// stored recordings gave, Fox's 0x400024 / 0x400025 / 0x40001A and Sonic's 0x5D0023 / 0x5D0024 (claim sm4sh.dead.ko-voice).
static u32 ko_voice_named(const Sm4shAudio *a, s32 kind, const char *tail)
{
    const size_t tl = strlen(tail);
    for (u32 i = 0; i < a->nbanks; i++) {
        const Bank *b = &a->bank[i];
        if (!b->voice || b->kind != kind || b->variant) continue;
        for (u32 r = 0; r < a->lt.nrows; r++) {
            if (a->lt.bank[r] != b->bk.id) continue;
            for (u32 k = 0; k < a->lt.n[r]; k++) {
                const u32 t = a->lt.entry[a->lt.first[r] + k];
                if (t >= b->bk.ntones) continue;
                const char *nm = b->bk.tone[t].name;
                const size_t l = strlen(nm);
                if (l >= tl && !strcasecmp(nm + l - tl, tail)) return r << 16 | k;
            }
        }
    }
    return NONE;
}

u32 sm4sh_audio_ko_voice(const Sm4shAudio *a, s32 kind, u32 n)
{
    static const char *const kTail[3][2] = { { "_MissFoot01", "_miss01" }, { "_MissFoot02", "_miss02" }, { "_Damage_hoshikie", "_hoshikie" } };
    if (!a || n > 2 || kind < 0) return NONE;
    u32 id = ko_voice_named(a, kind, kTail[n][0]);
    if (id == NONE) id = ko_voice_named(a, kind, kTail[n][1]);
    return id == NONE && n == 1 ? sm4sh_audio_ko_voice(a, kind, 0) : id;   // (no second scream: the first)
}

// --- sounds -------------------------------------------------------------------------------------------------

u32 sm4sh_audio_event_roll(const FxInst *fi)
{
    u32 h = (u32)fi->tick * 2654435761u ^ (u32)fi->ev.entity * 40503u ^ fi->ev.seq * 97u;
    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    return h;
}

// SM_SFX_LOG=1: each sound started and each stop that ends one, on stderr (the app and sm4shsim alike; ult_audio.c's switch)
static bool sfx_log(void)
{
    static int on = -1;
    if (on < 0) on = getenv("SM_SFX_LOG") != NULL;
    return on != 0;
}

static bool older(const Inst *in, const FxInst *fi)
{
    return in->key_tick < fi->tick || (in->key_tick == fi->tick && in->key_seq < fi->ev.seq);
}

static Inst *inst_new(Sm4shAudio *a)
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

// Whose sounds an event's are: AuSetup.who, else the kind the event names (S4_EV_SE's) in its first
// costume of the setup. Kind -1: not known.
static void owner_of(const Sm4shAudio *a, const FxInst *fi, s32 *kind, s32 *costume)
{
    *kind = -1;
    *costume = 0;
    if (a->who && a->who(a->who_user, fi->ev.entity, kind, costume)) return;
    *kind = -1;
    s32 k = fi->ev.kind == S4_EV_SE && fi->ev.nargs > 3 ? (s32)fi->ev.args[3] : -1;
    if (k >= 0 && k < SM4SH_NKINDS_V117) *kind = k, *costume = a->kind_costume[k];
}

static void start(Sm4shAudio *a, FxInst *fi, u32 id, u32 asked, u32 flags, bool pos3d)
{
    Bank *b;
    u32 t;
    s32 okind, ocostume;
    owner_of(a, fi, &okind, &ocostume);
    if (id == NONE || !resolve_for(a, id, okind, ocostume, &b, &t)) return;
    const AuPcm *p = bank_pcm(b, t);
    if (!p) return;
    s32 owner = fi->ev.entity;
    // another tone of the same recording, asked while the owner's first one plays on, is not heard: Cloud's entrance asks Appear01 then
    // Appear01_02 13 ticks later, Appear02 then Appear03 16 later (two recordings, each named twice); the game's mix has the first of each
    // pair and nothing at the second (Cemu's capture, gfx_entry_rosetta_cloud; claim sm4sh.audio.shared-tone-once). Not a tone of the recording
    // at another pitch: Mr. Game & Watch's jab plays Wave04_Mi and, 3 ticks later, Wave04_Hi (one wave, +702 cents), and the game's mix has both
    // (snd_gamewatch_jab: 2820 Hz, then 4230 Hz, a fifth up, over it); ours dropped the second, the 2026-12-28 playtest's "his jab sounds wrong"
    const u8 *stream = b->file + b->bk.tone[t].off;
    const f32 cents = b->bk.tone[t].cents;
    for (u32 i = 0; i < MAX_INST; i++) {
        const Inst *o = &a->inst[i];
        if (o->active && o->owner == owner && o->stream == stream && o->cents == cents && o->id != id && !o->ducked && older(o, fi) &&
            au_voice_alive(a->mix, o->voice)) return;
    }
    if (b->voice)   // a fighter's new voice cuts its last one
        for (u32 i = 0; i < MAX_INST; i++) {
            Inst *o = &a->inst[i];
            if (o->active && o->owner == owner && o->bus == AU_BUS_VOICE && older(o, fi)) au_voice_release(a->mix, o->voice, RELEASE_FRAMES);
        }
    f32 db = b->bk.tone[t].volume_db;
    f32 vol = LEVEL * powf(10.0F, (db < -60.0F ? -60.0F : db) / 20.0F);
    Inst *in = inst_new(a);
    // (the tone's pitch: claim sm4sh.audio.tone-pitch)
    const f32 pitch = b->bk.tone[t].cents != 0.0F ? exp2f(b->bk.tone[t].cents / 1200.0F) : 1.0F;
    AuVoiceDesc d = { p, vol, 0.5F, pitch, b->voice ? AU_BUS_VOICE : AU_BUS_SFX, (u8)(b->voice ? 2 : 1), owner,
                      pos3d ? POS_WEIGHT : 0.0F, (u32)(in - a->inst), 0, 0 };
    au_label_apply(&d, &a->cause, b->bk.tone[t].name);
    u32 h = au_voice_start(a->mix, &d);
    if (!h) return;
    memset(in, 0, sizeof *in);
    in->active = 1;
    in->voice = h;
    in->cause = fi->user;
    in->owner = owner;
    in->key_tick = fi->tick;
    in->key_seq = fi->ev.seq;
    in->id = id;
    in->asked = asked;
    in->flags = flags;
    in->bus = (u8)d.bus;
    in->loops = p->loop;
    in->name = b->bk.tone[t].name;
    in->stream = stream;
    in->cents = cents;
    if (sfx_log())
        fprintf(stderr, "sfx: tick %llu ent %d play %s flags 0x%x%s\n", (unsigned long long)fi->tick, owner, in->name ? in->name : "?", flags, p->loop ? " loop" : "");
}

static bool inhibited(Sm4shAudio *a, s32 owner, u32 id, u64 tick)
{
    for (u32 i = 0; i < MAX_INHIBIT; i++) {
        const Inhibit *h = &a->inhibit[i];
        if (h->active && h->owner == owner && h->id == id && tick < h->until) return true;
    }
    return false;
}

static void spawn_se(Sm4shAudio *a, FxInst *fi)
{
    const u32 *g = fi->ev.args;
    fi->user = ++a->next_cause;
    if (inhibited(a, fi->ev.entity, g[0], fi->tick)) return;
    if (g[1] & S4SE_F_WEAPON) {   // (the fighter's own script plays the shot's sound on the same tick: one sound, not two)
        for (u32 i = 0; i < MAX_INST; i++) {
            const Inst *o = &a->inst[i];
            if (o->active && o->asked == g[0] && o->key_tick + 3 >= fi->tick && o->key_tick <= fi->tick + 3 && !(o->flags & S4SE_F_WEAPON)) return;
        }
    }
    // (one sound a tick: the same sound asked twice by one owner on one tick plays once. A looping motion the status restarts at each wrap (Toon Link's
    // bow charge, SpecialNLoop) runs its sound script at the wrap and again from its restart, and the loop sound played two or three times over
    // each pass; the game's sound is one per pass. Claim sm4sh.audio.one-per-tick)
    for (u32 i = 0; i < MAX_INST; i++) {
        const Inst *o = &a->inst[i];
        if (o->active && o->owner == fi->ev.entity && o->asked == g[0] && o->flags == g[1] && o->key_tick == fi->tick && o->key_seq != fi->ev.seq) return;
    }
    if (g[1] & S4SE_F_UNIQUE)   // (the unique test's play: not while the owner's sound of the tested id plays on)
        for (u32 i = 0; i < MAX_INST; i++) {
            const Inst *o = &a->inst[i];
            if (o->active && o->owner == fi->ev.entity && !o->ducked && (o->asked == g[2] || o->id == g[2]) && older(o, fi) && au_voice_alive(a->mix, o->voice)) return;
        }
    if (g[1] & S4SE_F_SLOT) {
        // the status's one held sound (0x2717): asked again while it plays, it plays on (Kirby's Hammer charge asks for its loop every
        // frame); another id takes its place (claim sm4sh.audio.msc-slot-status)
        for (u32 i = 0; i < MAX_INST; i++) {
            Inst *o = &a->inst[i];
            if (!o->active || o->owner != fi->ev.entity || !(o->flags & S4SE_F_SLOT) || o->ducked || !older(o, fi) || !au_voice_alive(a->mix, o->voice)) continue;
            if (o->asked == g[0]) return;
            au_voice_release(a->mix, o->voice, RELEASE_FRAMES);
            o->active = 0;
        }
    }
    u32 id = sm4sh_audio_seq_pick(a, (s32)g[3], g[0], sm4sh_audio_event_roll(fi));
    au_cause_take(&a->cause, &kS4Labels, &fi->ev, (g[1] & S4SE_F_STEP) ? AU_LABEL_STEP : 0, g[0], -1, 0, -1);
    start(a, fi, id, g[0], g[1], !(g[1] & S4SE_F_NO3D));
}

static void spawn_stop(Sm4shAudio *a, FxInst *fi)
{
    u32 id = fi->ev.args[0], sflags = fi->ev.args[1];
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
        bool hit;
        if (sflags & S4STOP_ALL) hit = true;
        else if (sflags & S4STOP_LOOPS) hit = in->loops != 0;
        else if (sflags & S4STOP_SPECIAL_END) hit = in->loops != 0 && !(in->flags & S4SE_F_REMAIN);
        else if (sflags & S4STOP_SLOT) hit = (in->flags & S4SE_F_SLOT) != 0;
        else if (sflags & S4STOP_TRANSIENT) hit = (in->flags & S4SE_F_TRANSIENT) != 0;
        // a status change: the status's own sounds. Which of the scripts' plays are "status" sounds isn't known
        // (the variants of Sound_Effect aren't read), so it takes the transient ones (claim sm4sh.audio.status-stop)
        // and the status's held sound, the MSC's 0x2717 (claim sm4sh.audio.msc-slot-status: Cloud's Limit Charge
        // loop, which no status code stops when a roll or a shield leaves the charge)
        else if (sflags & S4STOP_STATUS) hit = (in->flags & (S4SE_F_TRANSIENT | S4SE_F_SLOT)) != 0;
        // a stop by id leaves the transient sounds (Pit's SpecialNFireS stops the charge's N01, a Transient_SE: the game's stop_se finds nothing,
        // -1, sp_pit_n_charge 331; claim sm4sh.audio.stop-id-transient)
        else hit = id && (in->id == id || in->asked == id) && !(in->flags & S4SE_F_TRANSIENT);
        if (!hit) continue;
        in->ducked++;
        au_voice_duck(a->mix, in->voice, true);
        st->inst[st->n++] = (u16)i;
    }
}

static void spawn_inhibit(Sm4shAudio *a, FxInst *fi)
{
    fi->user = ++a->next_cause;
    Inhibit *h = NULL;
    for (u32 i = 0; i < MAX_INHIBIT && !h; i++)
        if (!a->inhibit[i].active || fi->tick >= a->inhibit[i].until) h = &a->inhibit[i];
    if (h) *h = (Inhibit){ 1, fi->user, fi->ev.entity, fi->ev.args[0], fi->tick + fi->ev.args[1] };
}

static void spawn_hit(Sm4shAudio *a, FxInst *fi)
{
    fi->user = ++a->next_cause;
    u32 id = sm4sh_audio_hit_sound(a, fi->ev.args[0], fi->ev.args[1]);
    au_cause_take(&a->cause, &kS4Labels, &fi->ev, AU_HINT_HIT, fi->ev.args[0], (s32)fi->ev.args[1], 4, (s32)fi->ev.args[0]);
    start(a, fi, id, id, 0, true);
}

static bool want(void *self, const SimEvent *ev)
{
    (void)self;
    return ev->game == SM_GAME_SM4SH && ((ev->kind >= S4_EV_SE && ev->kind <= S4_EV_COMMON_SE) || ev->kind == SM_EV_NARRATE);
}

static Bank *bank_by_path(Sm4shAudio *a, const char *path);

// The narrator's name for a fighter kind (the 1.1.7 kind table), its bank and tone; false none. The base game's
// fighters are in snd_se_narration_characall (which also keeps silent tones for Brawl's cut fighters, and the
// Koopalings' "Roy"), each DLC fighter's in a bank of its own. Mapped by the tones' names (claim
// sm4sh.audio.characall); Giga Bowser, Wario-Man, the giant and Mega fighters and the Fighting Mii Team have none.
bool sm4sh_audio_name_tone(s32 kind, const char **bank, const char **tone)
{
#define BANK "sound/se/snd_se_narration_characall"
#define TONE "snd_se_narration_characall_"
    static const struct { const char *kind, *bank, *tone; } kNames[] = {
        { "miifighter", BANK ".nus3bank", TONE "MiiFighter" }, { "miiswordsman", BANK ".nus3bank", TONE "MiiSword" },
        { "miigunner", BANK ".nus3bank", TONE "MiiGunner" }, { "mario", BANK ".nus3bank", TONE "mario" },
        { "donkey", BANK ".nus3bank", TONE "Donkey" }, { "link", BANK ".nus3bank", TONE "Link" },
        { "samus", BANK ".nus3bank", TONE "Samus" }, { "yoshi", BANK ".nus3bank", TONE "Yoshi" },
        { "kirby", BANK ".nus3bank", TONE "Kirby" }, { "fox", BANK ".nus3bank", TONE "Fox" },
        { "pikachu", BANK ".nus3bank", TONE "Pikachu" }, { "luigi", BANK ".nus3bank", TONE "Luigi" },
        { "captain", BANK ".nus3bank", TONE "Captain" }, { "ness", BANK ".nus3bank", TONE "Ness" },
        { "peach", BANK ".nus3bank", TONE "Peach" }, { "koopa", BANK ".nus3bank", TONE "Koopa" },
        { "zelda", BANK ".nus3bank", TONE "Zelda" }, { "sheik", BANK ".nus3bank", TONE "Shiek" },
        { "marth", BANK ".nus3bank", TONE "Marth" }, { "gamewatch", BANK ".nus3bank", TONE "GameWatch" },
        { "ganon", BANK ".nus3bank", TONE "Ganon" }, { "falco", BANK ".nus3bank", TONE "Falco" },
        { "wario", BANK ".nus3bank", TONE "Wario" }, { "metaknight", BANK ".nus3bank", TONE "Metaknight" },
        { "pit", BANK ".nus3bank", TONE "Pit" }, { "szerosuit", BANK ".nus3bank", TONE "SZerosuit" },
        { "pikmin", BANK ".nus3bank", TONE "Pikmin" }, { "diddy", BANK ".nus3bank", TONE "Diddy" },
        { "dedede", BANK ".nus3bank", TONE "Dedede" }, { "ike", BANK ".nus3bank", TONE "Ike" },
        { "lucario", BANK ".nus3bank", TONE "Lucario" }, { "robot", BANK ".nus3bank", TONE "Robot" },
        { "toonlink", BANK ".nus3bank", TONE "Toonlink" }, { "lizardon", BANK ".nus3bank", TONE "PokeLizardon" },
        { "sonic", BANK ".nus3bank", TONE "Sonic" }, { "purin", BANK ".nus3bank", TONE "Purin" },
        { "mariod", BANK ".nus3bank", TONE "MarioD" }, { "lucina", BANK ".nus3bank", TONE "Lucina" },
        { "pitb", BANK ".nus3bank", TONE "PitB" }, { "rosetta", BANK ".nus3bank", TONE "Rosetta" },
        { "wiifit", BANK ".nus3bank", TONE "Wiifit" }, { "littlemac", BANK ".nus3bank", TONE "Littlemac" },
        { "murabito", BANK ".nus3bank", TONE "Murabito" }, { "palutena", BANK ".nus3bank", TONE "Palutena" },
        { "reflet", BANK ".nus3bank", TONE "Reflet" }, { "duckhunt", BANK ".nus3bank", TONE "Duckhunt" },
        { "koopajr", BANK ".nus3bank", TONE "Koopajr" }, { "shulk", BANK ".nus3bank", TONE "Shulk" },
        { "gekkouga", BANK ".nus3bank", TONE "Gekkouga" }, { "pacman", BANK ".nus3bank", TONE "Pacman" },
        { "rockman", BANK ".nus3bank", TONE "Rockman" }, { "mewtwo", BANK "_Mewtwo.nus3bank", TONE "Mewtwo" },
        { "ryu", BANK "_Ryu.nus3bank", TONE "Ryu" }, { "lucas", BANK "_Lucas.nus3bank", TONE "Lucas_Append" },
        { "roy", BANK "_Roy.nus3bank", TONE "Roy_Append" }, { "cloud", BANK "_Cloud.nus3bank", TONE "Cloud" },
        { "bayonetta", BANK "_Bayonetta.nus3bank", TONE "Bayonetta" }, { "kamui", BANK "_Kamui.nus3bank", TONE "Kamui" },
    };
#undef BANK
#undef TONE
    const char *k = sm4sh_kind_name(kind);
    for (u32 i = 0; k && i < sizeof kNames / sizeof kNames[0]; i++)
        if (!strcmp(kNames[i].kind, k)) {
            *bank = kNames[i].bank;
            *tone = kNames[i].tone;
            return true;
        }
    return false;
}

bool sm4sh_audio_name_tone_costume(s32 kind, s32 name_index, char *out, size_t n)
{
    static const struct { const char *kind; s32 index; const char *tone; } kOwn[] = {
        { "koopajr", 2, "Larry" }, { "koopajr", 3, "Roy" },    { "koopajr", 4, "Wendy" },  { "koopajr", 5, "Iggy" },
        { "koopajr", 6, "Morton" }, { "koopajr", 7, "Lemmy" }, { "koopajr", 8, "Ludwig" }, { "pikmin", 5, "PikminAlph" },
    };
    const char *k = sm4sh_kind_name(kind), *bank, *tone;
    if (!k || name_index < 2 || !sm4sh_audio_name_tone(kind, &bank, &tone)) return false;
    for (u32 i = 0; i < sizeof kOwn / sizeof kOwn[0]; i++)
        if (!strcmp(kOwn[i].kind, k) && kOwn[i].index == name_index) return snprintf(out, n, "snd_se_narration_characall_%s", kOwn[i].tone) > 0;
    return snprintf(out, n, "%s_c%02d", tone, (int)name_index - 1) > 0;
}

// SM_EV_NARRATE: the narrator's tone, centred, on the voice bus (a name's bank is loaded when first called)
static void spawn_narrate(Sm4shAudio *a, FxInst *fi)
{
    fi->user = ++a->next_cause;
    u32 c = fi->ev.args[0];
    Bank *b = NULL;
    u32 t = NONE;
    const char *bank, *tone;
    if (c == SM_CALL_NAME || c == SM_CALL_WINNER_IS) {
        if (c == SM_CALL_WINNER_IS) bank = SM4SH_NARRATION_MENU_BANK, tone = SM4SH_WINNER_IS_TONE;
        else if (fi->ev.nargs < 3 || fi->ev.args[1] != SM_GAME_SM4SH || !sm4sh_audio_name_tone((s32)fi->ev.args[2], &bank, &tone)) return;
        bank_load(a, bank, -1);
        b = bank_by_path(a, bank);
        char own[96];   // (args[3]: the costume + 1: its own call where it has one, sm4sh_costume.h)
        if (b && c == SM_CALL_NAME && fi->ev.nargs >= 4 && fi->ev.args[3] &&
            sm4sh_audio_name_tone_costume((s32)fi->ev.args[2], sm4sh_costume_name_index((s32)fi->ev.args[2], (s32)fi->ev.args[3] - 1), own, sizeof own))
            for (u32 i = 0; i < b->bk.ntones && t == NONE; i++)
                if (!strcasecmp(b->bk.tone[i].name, own)) t = i;
        for (u32 i = 0; b && i < b->bk.ntones && t == NONE; i++)
            if (!strcasecmp(b->bk.tone[i].name, tone)) t = i;
    } else if (a->call_bank >= 0 && c < SM_CALL_COUNT) {
        b = &a->bank[a->call_bank];
        t = a->call_tone[c];
    }
    if (!b || t == NONE) return;
    const AuPcm *p = bank_pcm(b, t);
    if (!p) return;
    f32 db = b->bk.tone[t].volume_db;
    Inst *in = inst_new(a);
    AuVoiceDesc d = { p, LEVEL * powf(10.0F, (db < -60.0F ? -60.0F : db) / 20.0F), 0.5F, 1.0F, AU_BUS_VOICE, 3, -1, 0.0F,
                      (u32)(in - a->inst), 0, 0 };
    AuCause cz;
    au_cause_hint(&cz, &kS4Labels, AU_LABEL_NARRATOR, fi->ev.args[0]);
    au_label_apply(&d, &cz, b->bk.tone[t].name);
    u32 h = au_voice_start(a->mix, &d);
    if (!h) return;
    memset(in, 0, sizeof *in);
    in->active = 1;
    in->voice = h;
    in->cause = fi->user;
    in->owner = -1;
    in->key_tick = fi->tick;
    in->key_seq = fi->ev.seq;
    in->bus = AU_BUS_VOICE;
}

static void spawn(void *self, FxInst *fi)
{
    Sm4shAudio *a = self;
    switch (fi->ev.kind) {
    case S4_EV_SE: spawn_se(a, fi); break;
    case S4_EV_SE_STOP: spawn_stop(a, fi); break;
    case S4_EV_SE_INHIBIT: spawn_inhibit(a, fi); break;
    case S4_EV_HIT_SE: spawn_hit(a, fi); break;
    case SM_EV_NARRATE: spawn_narrate(a, fi); break;
    case S4_EV_COMMON_SE: {
        fi->user = ++a->next_cause;
        const u32 c = fi->ev.args[0];
        u32 id = NONE;
        u8 hint = 0;
        if (c == S4_COMMON_CLANK) id = common_id(a, "snd_se_common_Sousatu"), hint = AU_LABEL_CLANK;
        if (c == S4_COMMON_KO_VOICE && fi->ev.nargs >= 3) {
            s32 kind, costume;
            owner_of(a, fi, &kind, &costume);
            id = sm4sh_audio_ko_voice(a, kind >= 0 ? kind : (s32)fi->ev.args[2], fi->ev.args[1]);
            hint = AU_LABEL_VOICE_KO;
        }
        au_cause_take(&a->cause, &kS4Labels, &fi->ev, hint, id, -1, 0, -1);
        start(a, fi, id, id, 0, true);
        break;
    }
    default: break;
    }
}

static Stop *stop_of(Sm4shAudio *a, u32 cause)
{
    for (u32 i = 0; i < MAX_STOPS; i++)
        if (a->stop[i].active && a->stop[i].cause == cause) return &a->stop[i];
    return NULL;
}

static void cancel(void *self, FxInst *fi)
{
    Sm4shAudio *a = self;
    if (!fi->user) return;
    if (fi->ev.kind == S4_EV_SE || fi->ev.kind == S4_EV_HIT_SE || fi->ev.kind == S4_EV_COMMON_SE || fi->ev.kind == SM_EV_NARRATE) {   // a mispredicted sound: 2 ms out
        for (u32 i = 0; i < MAX_INST; i++) {
            Inst *in = &a->inst[i];
            if (!in->active || in->cause != fi->user) continue;
            au_voice_cancel(a->mix, in->voice);
            in->active = 0;
        }
    } else if (fi->ev.kind == S4_EV_SE_STOP) {   // a mispredicted stop: its sounds come back
        Stop *st = stop_of(a, fi->user);
        if (!st) return;
        for (u32 k = 0; k < st->n; k++) {
            Inst *in = &a->inst[st->inst[k]];
            if (!in->active || !in->ducked) continue;
            in->ducked--;
            au_voice_duck(a->mix, in->voice, false);
        }
        st->active = 0;
    } else if (fi->ev.kind == S4_EV_SE_INHIBIT) {
        for (u32 i = 0; i < MAX_INHIBIT; i++)
            if (a->inhibit[i].active && a->inhibit[i].cause == fi->user) a->inhibit[i].active = 0;
    }
}

static void final(void *self, FxInst *fi)
{
    Sm4shAudio *a = self;
    if (fi->ev.kind != S4_EV_SE_STOP || !fi->user) return;
    Stop *st = stop_of(a, fi->user);
    if (!st) return;
    for (u32 k = 0; k < st->n; k++) {
        Inst *in = &a->inst[st->inst[k]];
        if (!in->active) continue;
        if (sfx_log() && au_voice_alive(a->mix, in->voice))
            fprintf(stderr, "sfx: tick %llu ent %d stopped %s (stop flags 0x%x, started tick %llu, flags 0x%x%s)\n", (unsigned long long)fi->tick, in->owner,
                    in->name ? in->name : "?", fi->ev.args[1], (unsigned long long)in->key_tick, in->flags, in->loops ? " loop" : "");
        au_voice_duck(a->mix, in->voice, false);
        au_voice_release(a->mix, in->voice, RELEASE_FRAMES);
        in->active = 0;
    }
    st->active = 0;
}

static void destroy(void *self) { sm4sh_audio_destroy(self); }

static bool music(void *self, AuMusicSource *out)
{
    Sm4shAudio *a = self;
    return sm4sh_music_source(a->music, a->mix, out);
}

static bool cue_song(void *self, const char *song) { return sm4sh_audio_play_song(self, song); }

AuGame sm4sh_audio_game(Sm4shAudio *a)
{
    AuGame g = { a, want, spawn, cancel, final, destroy, music, cue_song, NULL, NULL };
    return g;
}

s32 sm4sh_audio_active(const Sm4shAudio *a)
{
    s32 n = 0;
    for (u32 i = 0; a && i < MAX_INST; i++) n += a->inst[i].active && au_voice_alive(a->mix, a->inst[i].voice);
    return n;
}

const char *sm4sh_audio_song(const Sm4shAudio *a) { return a && a->music ? sm4sh_music_name(a->music) : ""; }

bool sm4sh_audio_play_song(Sm4shAudio *a, const char *song)
{
    if (!a || !song || !a->mix) return false;
    Sm4shMusic *m = sm4sh_music_start_song(a->mix, NULL, song);   // (it takes the mixer's music itself)
    if (!m) return false;
    sm4sh_music_free(a->music);   // (the mixer reads the new one now)
    a->music = m;
    return true;
}


// --- setup --------------------------------------------------------------------------------------------------

typedef struct Files {
    char bank[MAX_BANKS][128];
    s32 bank_kind[MAX_BANKS];
    u32 nbank;
    struct { s32 kind; char path[128]; } seq[MAX_KINDS];
    u32 nseq;
    s32 cur_kind;
    u32 cur_variants;   // bits: the costume banks the setup's costumes of cur_kind take
} Files;

// fighter/<name>/sound/: its se and vc banks (not the cheer, not Kirby's copy voices; a costume's bank
// if a costume in the match takes it) and its soundseq
static void sound_walk(const char *path, u32 size, u32 flags, void *user)
{
    (void)size, (void)flags;
    Files *f = user;
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    size_t n = strlen(base);
    bool bank = n > 10 && !strcmp(base + n - 9, ".nus3bank") && (!strncmp(base, "snd_se_", 7) || !strncmp(base, "snd_vc_", 7)) &&
                !strstr(base, "_ouen") && !strstr(base, "Kirby_copy");
    s32 v = bank ? path_variant(path) : 0;
    if (v > 0 && (v >= 32 || !(f->cur_variants & (1u << v)))) bank = false;
    if (bank && f->nbank < MAX_BANKS) {
        f->bank_kind[f->nbank] = f->cur_kind;
        snprintf(f->bank[f->nbank++], 128, "%s", path);
    }
    if (!strncmp(base, "soundseq_", 9) && n > 4 && !strcmp(base + n - 4, ".sqb") && f->nseq < MAX_KINDS) {
        f->seq[f->nseq].kind = f->cur_kind;
        snprintf(f->seq[f->nseq++].path, 128, "%s", path);
    }
}

static void setup_files(Sm4shFs *fs, const AuSetup *s, Files *f)
{
    memset(f, 0, sizeof *f);
    f->bank_kind[f->nbank] = -1;
    snprintf(f->bank[f->nbank++], 128, "sound/se/snd_se_joucyu.nus3bank");
    // the items' banks (soundlabeltable slot 0x35 and on: the common item code's pick-up, throw and landing sounds, the items' own
    // scripts' (the Beam Sword's PLAY_SE_REMAIN 0x350067); a fighter's item (Diddy Kong's peel, R.O.B.'s lying Gyro) is one of them with
    // the switch off, so they load with every match (claim sm4sh.audio.item-bank)
    for (u32 k = 0; k < 2; k++) {
        f->bank_kind[f->nbank] = -1;
        snprintf(f->bank[f->nbank++], 128, k ? "sound/se/snd_se_item_add.nus3bank" : "sound/se/snd_se_item.nus3bank");
    }
    for (s32 i = 0; s && i < s->nfighters && i < AU_SETUP_FIGHTERS; i++) {
        s32 k = s->fighter_kinds[i];
        if (k < 0 || k >= SM4SH_NKINDS_V117) continue;
        bool seen = false;
        for (s32 j = 0; j < i; j++) seen |= s->fighter_kinds[j] == k;
        if (seen) continue;
        char prefix[96];
        snprintf(prefix, sizeof prefix, "fighter/%s/sound/", kSm4shKindNamesV117[k]);
        f->cur_kind = k;
        f->cur_variants = 0;
        for (s32 j = i; j < s->nfighters && j < AU_SETUP_FIGHTERS; j++) {
            s32 v = s->fighter_kinds[j] == k ? sm4sh_audio_costume_variant(k, s->fighter_costumes[j]) : 0;
            if (v > 0 && v < 32) f->cur_variants |= 1u << v;
        }
        sm_lock(SM_GAME_SM4SH);
        sm4sh_fs_walk_prefix(fs, prefix, sound_walk, f);
        sm_unlock(SM_GAME_SM4SH);
    }
}

static const AuPolicy kPolicy = { 64, au_policy_lowest };

Sm4shAudio *sm4sh_audio_create(AuMixer *mix, const AuSetup *setup)
{
    Sm4shFs *fs = sm4sh_loader_fs();
    if (!fs) {
        fprintf(stderr, "sm4sh audio: the game isn't open; Smash 4 plays silent\n");
        return NULL;
    }
    Sm4shAudio *a = calloc(1, sizeof *a);
    a->mix = mix;
    a->fs = fs;
    u32 n;
    u8 *lt = load("sound/config/soundlabeltable.bin", &n);
    if (!lt || !sm4sh_labeltable_parse(lt, n, &a->lt)) {
        fprintf(stderr, "sm4sh audio: no sound/config/soundlabeltable.bin; Smash 4 plays silent\n");
        free(lt);
        free(a);
        return NULL;
    }
    free(lt);
    Files f;
    setup_files(fs, setup, &f);
    for (u32 i = 0; i < f.nbank; i++) bank_load(a, f.bank[i], f.bank_kind[i]);
    // a costume's bank stands in for the fighter's bank of the same file name without "_c<NN>"
    for (u32 i = 0; i < a->nbanks; i++) {
        Bank *c = &a->bank[i];
        size_t n = strlen(c->path);
        if (!c->variant || n < 14) continue;
        char base[128];
        snprintf(base, sizeof base, "%.*s.nus3bank", (int)(n - 13), c->path);
        for (u32 j = 0; j < a->nbanks; j++)
            if (!strcmp(a->bank[j].path, base)) c->replaces = a->bank[j].bk.id;
    }
    for (s32 k = 0; k < SM4SH_NKINDS_V117; k++) a->kind_costume[k] = 0;
    for (s32 i = setup ? setup->nfighters - 1 : -1; i >= 0; i--)
        if (i < AU_SETUP_FIGHTERS && setup->fighter_kinds[i] >= 0 && setup->fighter_kinds[i] < SM4SH_NKINDS_V117)
            a->kind_costume[setup->fighter_kinds[i]] = setup->fighter_costumes[i];
    if (setup) a->who = setup->who, a->who_user = setup->who_user;
    for (u32 i = 0; i < f.nseq && a->nseqs < MAX_KINDS; i++) {
        u8 *q = load(f.seq[i].path, &n);
        u32 file = 0;
        Sm4shSeq *s = q ? sm4sh_sqb_parse(q, n, &n, &file) : NULL;
        free(q);
        if (!s) continue;
        a->seqs[a->nseqs].file = file;
        a->seqs[a->nseqs].kind = f.seq[i].kind;
        a->seqs[a->nseqs].seq = s;
        a->seqs[a->nseqs++].n = n;
    }
    a->call_bank = -1;
    if (setup && setup->music) narrator_load(a);   // the countdown's and the end's calls on a Smash 4 stage
    au_mix_set_policy(mix, &kPolicy);
    if (setup && setup->music && setup->stage_name) a->music = sm4sh_music_start_song(mix, setup->stage_name, setup->song);
    return a;
}

void sm4sh_audio_destroy(Sm4shAudio *a)
{
    if (!a) return;
    if (a->mix) {
        au_voice_kill_adapters(a->mix);   // their PCM is ours (the frontend's kept voices, au_mix.h, aren't)
        if (a->music) {
            a->mix->music.read = NULL;   // and so is the stream's
            a->mix->music_on = false;
        }
    }
    sm4sh_music_free(a->music);
    for (u32 i = 0; i < a->nbanks; i++) {
        Bank *b = &a->bank[i];
        for (u32 k = 0; k < b->bk.ntones; k++) free(b->pcm_data[k]);
        free(b->pcm);
        free(b->pcm_data);
        free(b->pcm_state);
        sm4sh_nus3bank_free(&b->bk);
        free(b->file);
    }
    for (u32 i = 0; i < a->nseqs; i++) free(a->seqs[i].seq);
    sm4sh_labeltable_free(&a->lt);
    free(a);
}

static Bank *bank_by_path(Sm4shAudio *a, const char *path)
{
    for (u32 i = 0; i < a->nbanks; i++)
        if (!strcmp(a->bank[i].path, path)) return &a->bank[i];
    return NULL;
}

u32 sm4sh_audio_export_bank(Sm4shAudio *a, const char *path, AuExportFn fn, void *user)
{
    if (!a) return 0;
    if (!bank_by_path(a, path)) bank_load(a, path, -1);
    Bank *b = bank_by_path(a, path);
    if (!b) return 0;
    const char *base = strrchr(path, '/');
    char group[96];
    snprintf(group, sizeof group, "%s", base ? base + 1 : path);
    char *dot = strstr(group, ".nus3bank");
    if (dot) *dot = 0;
    u32 n = 0;
    for (u32 t = 0; t < b->bk.ntones; t++) {
        const AuPcm *p = bank_pcm(b, t);
        if (!p || !p->frames) continue;
        fn(user, group, b->bk.tone[t].name, p);
        n++;
    }
    return n;
}

// The narrator's tone for each SmCall in snd_se_narration_common (a Smash 4 stage's countdown and end; the tones'
// names: claim sm4sh.audio.narration).
static void narrator_load(Sm4shAudio *a)
{
    for (u32 c = 0; c < SM_CALL_COUNT; c++) a->call_tone[c] = NONE;
    bank_load(a, SM4SH_NARRATION_BANK, -1);
    Bank *b = bank_by_path(a, SM4SH_NARRATION_BANK);
    if (!b) return;
    a->call_bank = (s32)(b - a->bank);
    for (u32 c = 0; c < SM_CALL_COUNT; c++) {
        const char *want = kSm4shCallTones[c];
        for (u32 t = 0; want && t < b->bk.ntones; t++)
            if (!strcasecmp(b->bk.tone[t].name, want)) a->call_tone[c] = t;
    }
}

u32 sm4sh_audio_bank_id(const Sm4shAudio *a, u32 id, bool *loaded)
{
    u32 bid = NONE, t;
    if (loaded) *loaded = false;
    if (!a || !sm4sh_labeltable_find(&a->lt, id, &bid, &t)) return NONE;
    if (loaded) *loaded = bank_of((Sm4shAudio *)a, bid) != NULL;
    return bid;
}
