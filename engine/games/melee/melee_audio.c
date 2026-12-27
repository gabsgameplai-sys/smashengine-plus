// melee_audio.c — Melee's sound, presentation side (see melee_audio.h). Not sim code: it runs on
// the frontend's thread between frames and inside the mixer's AX-frame ticker, and never touches
// a World.
#include "melee_audio.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "au_dsp.h"
#include "melee_dat.h"
#include "melee_fighters.h"
#include "melee_game.h"
#include "melee_iso.h"
#include "melee_sound.h"
#include "sm_cache.h"
#include "sm_lock.h"
#include "au_label.h"

// --- the sounds' labels (au_label.h) ------------------------------------------------------------------------------------------
// The motion states (ftCommon_MotionState, melee_game.h's MS_*) as shared groups; the fighters' own from MS_COUNT (341). Melee has
// no smash-charge state (the charge is a flag of the smash's own) and no Final Smash.
static u8 melee_label_group(s32 st)
{
    if (st >= MS_COUNT) return AU_GRP_SPECIAL;
    if (st >= MS_DEADDOWN && st <= MS_DEADUPFALLHITCAMERAICE) return AU_GRP_DEAD;
    if (st >= MS_ENTRY && st <= MS_ENTRYEND) return AU_GRP_ENTRY;
    if (st >= MS_WALKSLOW && st <= MS_RUNBRAKE) return AU_GRP_MOVE;
    if (st >= MS_KNEEBEND && st <= MS_JUMPAERIALB) return AU_GRP_JUMP;
    if (st == MS_LANDING || st == MS_LANDINGFALLSPECIAL || (st >= MS_LANDINGAIRN && st <= MS_LANDINGAIRLW)) return AU_GRP_LAND;
    if (st >= MS_ATTACKS4HI && st <= MS_ATTACKLW4) return AU_GRP_SMASH;
    if (st >= MS_ATTACK11 && st <= MS_ATTACKAIRLW) return AU_GRP_ATTACK;
    if (st == MS_DOWNATTACKU || st == MS_DOWNATTACKD || st == MS_CLIFFATTACKSLOW || st == MS_CLIFFATTACKQUICK) return AU_GRP_ATTACK;
    if (st >= MS_DAMAGEHI1 && st <= MS_DAMAGEFLYROLL) return AU_GRP_DAMAGE;
    if (st >= 92 && st < MS_GUARDON) return AU_GRP_ITEM;                     // the item statuses (LightGet .. the item swings and shots)
    if (st == MS_GUARDSETOFF) return AU_GRP_GUARD_HIT;
    if (st >= MS_GUARDON && st <= MS_GUARDREFLECT) return AU_GRP_GUARD;
    if (st >= MS_DOWNBOUNDU && st <= MS_PASSIVESTANDB) return AU_GRP_DAMAGE;  // the downs and techs
    if (st >= MS_SHIELDBREAKFLY && st <= MS_FURAFURA) return AU_GRP_SHIELD_BREAK;
    if (st >= MS_CATCH && st <= MS_THROWLW) return AU_GRP_THROW;
    if (st >= MS_CAPTUREPULLEDHI && st <= MS_CAPTUREJUMP) return AU_GRP_DAMAGE;
    if (st >= MS_ESCAPEF && st <= MS_ESCAPEAIR) return AU_GRP_DODGE;
    if (st >= MS_THROWNF && st <= MS_THROWNLW) return AU_GRP_DAMAGE;
    if (st >= MS_CLIFFCATCH && st <= MS_CLIFFJUMPQUICK2) return AU_GRP_LEDGE;
    if (st == MS_APPEALSR || st == MS_APPEALSL) return AU_GRP_TAUNT;
    return AU_GRP_NONE;
}

// A hitbox's element: Melee's ids are the shared enum's (sm_xhit.h SM_EL_*: 1 fire, 2 electric, 3 slash, 5 ice, 13 darkness, 15 flower)
static u8 melee_label_element(u32 el, u32 sound, u32 game)
{
    (void)sound, (void)game;
    switch (el) {
    case 1: return AU_EL_FIRE;
    case 2: return AU_EL_ELECTRIC;
    case 3: return AU_EL_SLASH;
    case 5: return AU_EL_ICE;
    case 13: return AU_EL_MAGIC;
    case 15: return AU_EL_GRASS;
    default: return AU_EL_PHYSICAL;
    }
}

static const AuLabelMap kMeleeLabels = { "melee", SM_GAME_MELEE, melee_label_group, melee_label_element, NULL, -17.0F };

// ref: melee lbcollision.c:lbColl_803B9880 (melee_sound.c's kHit: 14 kinds x 3 severities): a hit sound's severity, -1 when the id
// isn't one or its kind's three are one sound
static s32 melee_label_hit_level(s32 id)
{
    static const s32 kHit[14 * 3] = {
        0x83D60, 0x83D60, 0x83D60, 0x5B, 0x5A, 0x59, 0x58, 0x57, 0x56, 0x6F, 0x70, 0x71,
        0x54, 0x54, 0x54, 0x5A, 0x59, 0xDF, 0xE1, 0xE1, 0xE1, 0x62, 0x63, 0x64,
        0x65, 0x66, 0x67, 0x4461B, 0x4461B, 0x4461B, 0xF1, 0xF1, 0xF1, 0x5E, 0x5D, 0x5C,
        0x35BAF, 0x35BB2, 0x35BB5, 0x83D60, 0x83D60, 0x20D,
    };
    for (u32 k = 0; k < 14 * 3; k++)
        if (kHit[k] == id) return kHit[k - k % 3] == kHit[k - k % 3 + 2] ? -1 : (s32)(k % 3);
    return -1;
}

#define AX_FRAME (AU_RATE / 200)   // the AX driver's callback: 5 ms
#define MAX_INST 96
#define MAX_STOPS 64
#define NBANKS 55
#define MAX_FID 2048
#define INST_VOICES 4

// ref: lb/lbaudio_ax.c ssm_files (the sound banks, by bank = sound id / 10000)
static const char *const kSsm[NBANKS] = {
    "main",   "pokemon", "nr_title", "nr_select", "nr_1p",   "nr_vs",    "captain", "clink",   "dk",       "drmario",
    "falco",  "fox",     "gkoopa",   "ice",       "kirby",   "koopa",    "link",    "luigi",   "mario",    "mars",
    "mewtwo", "ness",    "peach",    "pichu",     "pikachu", "purin",    "samus",   "zs",      "yoshi",    "gw",
    "ganon",  "emblem",  "mhands",   "kirbytm",   "castle",  "corneria", "greatbay", "kongo",  "mutecity", "onett",
    "zebes",  "garden",  "klaid",    "greens",    "venom",   "bigblue",  "fourside", "pupupu", "pstadium", "1padv",
    "ending", "nr_name", "1pend",    "last",      "end",
};

// ref: lb/lbaudio_ax.c hps_files (a song id is its index)
static const char *const kHps[] = {
    "1p_qk",    "akaneia",  "baloon",   "bigblue",  "castle",     "continue",   "corneria",   "docmari",   "ending",
    "famidemo", "ff_1p01",  "ff_1p02",  "ff_bad",   "ff_dk",      "ff_emb",     "ff_flat",    "ff_fox",    "ff_fzero",
    "ff_good",  "ff_ice",   "ff_kirby", "ff_link",  "ff_mario",   "ff_nes",     "ff_poke",    "ff_samus",  "ff_step1",
    "ff_step2", "ff_step3", "ff_yoshi", "flatzone", "fourside",   "gameover",   "garden",     "greatbay",  "greens",
    "howto",    "howto_s",  "hyaku",    "hyaku2",   "icemt",      "inis1_01",   "inis1_02",   "inis2_01",  "inis2_02",
    "intro_es", "intro_nm", "item_h",   "item_s",   "izumi",      "kongo",      "kraid",      "menu01",    "menu02",
    "menu3",    "mrider",   "mutecity", "old_dk",   "old_kb",     "old_ys",     "onetto",     "onetto2",   "opening",
    "pokesta",  "pstadium", "pura",     "rcruise",  "s_info1",    "s_info2",    "s_info3",    "s_new1",    "s_new2",
    "s_newcom", "s_select", "saria",    "shrine",   "siren",      "smari3",     "sp_end",     "sp_giga",   "sp_metal",
    "sp_zako",  "swm_15min", "target",  "venom",    "vl_battle",  "vl_castle",  "vl_corneria", "vl_cosmos", "vl_figure1",
    "vl_figure2", "vl_fzero", "vl_last_v2", "vs_hyou1", "vs_hyou2", "yorster",  "ystory",     "zebes",     "testnz",
};

// The fighter's bank by the engine's FighterKind names (melee_fighters.h), as lbAudioAx's per
// character table (lbl_803BB3C0) loads them.
static const struct { const char *fighter, *ssm; } kFighterSsm[] = {
    { "mario", "mario" },     { "fox", "fox" },         { "captain", "captain" }, { "donkey", "dk" },
    { "kirby", "kirby" },     { "koopa", "koopa" },     { "link", "link" },       { "seak", "zs" },
    { "ness", "ness" },       { "peach", "peach" },     { "popo", "ice" },        { "nana", "ice" },
    { "pikachu", "pikachu" }, { "samus", "samus" },     { "yoshi", "yoshi" },     { "purin", "purin" },
    { "mewtwo", "mewtwo" },   { "luigi", "luigi" },     { "mars", "mars" },       { "zelda", "zs" },
    { "clink", "clink" },     { "drmario", "drmario" }, { "falco", "falco" },     { "pichu", "pichu" },
    { "gamewatch", "gw" },    { "ganon", "ganon" },     { "emblem", "emblem" },   { "gkoopa", "gkoopa" },
    { "masterhand", "mhands" }, { "crazyhand", "mhands" },
};

// The stages the engine plays: their file, StKind and GrKind (gr/forward.h).
static const struct { const char *name, *file; s32 stkind, grkind; } kStage[] = {
    { "last", "GrNLa.dat", 0x20, 0x25 },    { "battle", "GrNBa.dat", 0x1F, 0x24 }, { "story", "GrSt.dat", 0x08, 0x0A },
    { "izumi", "GrIz.dat", 0x02, 0x0C },    { "pstadium", "GrPs.dat", 0x03, 0x10 },
    { "oldpupupu", "GrOp.dat", 0x1C, 0x1C }, { "kongo", "GrKg.dat", 0x05, 0x04 },  { "pura", "GrPu.dat", 0x17, 0x11 },
    { "corneria", "GrCn.dat", 0x07, 0x0E }, { "garden", "GrGd.dat", 0x0C, 0x05 },
};

typedef struct Bank {
    u8 *file;
    u32 size, base, count, data_off;
    u32 *entry;            // each sound's offset in the file
    bool tried;
} Bank;

typedef struct Inst {      // one running .sem script (an HSD_SM)
    u8 active, running, keyed_off;
    u32 id;
    u32 pc, end;           // word index into the .sem, and its end
    s32 next;              // AX frame it runs at next (x30)
    u32 flags;             // pending changes (AXDriverExec's bits) and 0x20000 / 0x10000
    u16 loop;
    u8 loop_inf;
    u8 pri, vol_s, vol_c, pan_s, pan_c;
    s16 pitch_s, pitch_c;  // cents: the script's (x20) and the caller's (fadetime)
    u16 fid;
    u32 voice[INST_VOICES];   // mixer handles; voice[0] is the current (vID)
    u32 track_key;         // 0, or the track it plays on (see track_key())
    s32 owner;
    u8 bus;
    u8 bed;                // a stage's background bed (is_bed): on the music bus, with the music's normalisation
    u8 ducked;
    u64 key_tick;          // the event's fx key (stops apply to older ones)
    u32 key_seq;
    u32 cause;             // the fx instance that started it
    AuCause why;           // what started it (au_label.h)
    // a sound object (0x27, lbAudioAx_800263E8)
    u8 obj, obj_mode, obj_pl, obj_pr;
    s8 obj_dir;
    u32 obj_end, obj_frames;
} Inst;

typedef struct Stop {      // a stop event and the instances it holds ducked
    u8 active;
    u32 cause;
    u16 n;
    u16 inst[MAX_INST];
} Stop;

struct MeleeAudio {
    AuMixer *mix;
    AuCause why;               // the sound being started (au_label.h): set by each spawn before start()
    u8 *sem;
    u32 sem_size, nbanks_sem, nscripts;
    const u8 *bank_start, *script_ptr;   // big-endian u32 arrays in sem
    Bank bank[NBANKS];
    AuPcm pcm[MAX_FID];
    s16 *pcm_data[MAX_FID];
    u8 pcm_state[MAX_FID];               // 0 not tried, 1 ok, 2 absent
    s32 stage;                           // kStage index, -1
    // the stage's floor materials (mpLib_803BF248[grkind][0..19])
    struct { s32 step[4], step_flag, land[4], land_flag, bound[4], bound_flag; } mat[20];
    bool have_mat;
    // the stage's music row (StageParam)
    s32 bgm_main, bgm_alt, bgm_mode, bgm_chance;
    u8 *hps;                             // the song's file (the stream reads it in place)
    s32 song;
    MeleeHps hs;                         // the stream decoder
    // running sounds
    Inst inst[MAX_INST];
    Stop stop[MAX_STOPS];
    u32 track_voice_key[64], track_voice[64];   // the last voice started on each track
    s32 ax_frame;
    u32 next_cause;
    u32 hash;                                   // presentation-local rolls (footstep pitch)
};

// --- data -------------------------------------------------------------------------------------------

static bool build_file(void *user, SmWriter *out, char *err, size_t errlen)
{
    const char *path = user;
    u32 size;
    sm_lock(SM_GAME_MELEE);   // the disc handle is the importers' too (sm_lock.h)
    u8 *b = melee_read_file(path, &size);
    sm_unlock(SM_GAME_MELEE);
    if (!b) {
        snprintf(err, errlen, "%s not on the disc", path);
        return false;
    }
    sm_put_bytes(out, b, size);
    free(b);
    return true;
}

// A disc file through the import cache (<root>/melee/sound/): the file as the disc has it.
static u8 *load(const char *path, u32 *size)
{
    SmCacheKey k = { "melee", "sound", path, melee_source(), 1 };
    u8 *b = NULL;
    size_t n = 0;
    char err[128];
    if (!sm_cache_get_or_build(&k, build_file, (void *)path, &b, &n, NULL, err, sizeof err)) return NULL;
    *size = (u32)n;
    return b;
}

static bool parse_sem(MeleeAudio *ma)
{
    const u8 *s = ma->sem;
    u32 o = 0, n = ma->sem_size;
#define NEED(x) do { if ((x) > n) return false; } while (0)
    NEED(o + 4);
    o += 4 + 4 * be_u32(s + o);                       // unused table (AXDriver_804D77A4)
    NEED(o + 4);
    o += 4 + 4 * be_u32(s + o);                       // pointer table (x77AC)
    NEED(o + 4);
    ma->nbanks_sem = be_u32(s + o);
    ma->bank_start = s + o + 4;
    o += 4 + 4 * ma->nbanks_sem;
    NEED(o + 4);
    ma->nscripts = be_u32(s + o);
    ma->script_ptr = s + o + 4;
    o += 4 + 4 * ma->nscripts;
    NEED(o);
#undef NEED
    return ma->nbanks_sem >= 1 && ma->nscripts > 0;
}

// The script of a sound id (HSD_AudioSFXStartParam): its first word and its end, false if none.
static bool script_of(const MeleeAudio *ma, s32 id, u32 *pc, u32 *end)
{
    if (id < 0) return false;
    u32 bank = (u32)id / 10000, idx = (u32)id % 10000;
    if (bank >= ma->nbanks_sem) return false;
    u32 k = be_u32(ma->bank_start + 4 * bank) + idx;
    if (k >= ma->nscripts) return false;
    if (bank + 1 < ma->nbanks_sem && k >= be_u32(ma->bank_start + 4 * (bank + 1))) return false;
    u32 off = be_u32(ma->script_ptr + 4 * k);
    if (off & 3 || off >= ma->sem_size) return false;
    *pc = off / 4;
    *end = ma->sem_size / 4;
    return true;
}

bool melee_audio_has_sound(const MeleeAudio *ma, s32 id)
{
    u32 pc, end;
    return ma && script_of(ma, id, &pc, &end);
}

static void bank_load(MeleeAudio *ma, u32 b)
{
    Bank *bk = &ma->bank[b];
    if (bk->tried || b >= NBANKS) return;
    bk->tried = true;
    char path[64];
    snprintf(path, sizeof path, "audio/us/%s.ssm", kSsm[b]);
    u32 size;
    u8 *f = load(path, &size);
    if (!f || size < 0x20) {
        free(f);
        return;
    }
    u32 hdr = be_u32(f), count = be_u32(f + 8), base = be_u32(f + 12);
    u32 *entry = calloc(count + 1, sizeof *entry);
    u32 o = 0x10;
    for (u32 i = 0; i < count; i++) {
        if (o + 8 > size) break;
        entry[i] = o;
        o += 8 + be_u32(f + o) * 0x40;
    }
    bk->file = f;
    bk->size = size;
    bk->count = count;
    bk->base = base;
    bk->data_off = (hdr + 0x10 + 31) & ~31u;   // HSD_SynthSFXHeaderLoadCallback: the samples follow, 32-aligned
    bk->entry = entry;
}

// The sample `fid`, decoded on first use (HSD_Synth_80389334's lookup; the addresses are nibbles
// from the bank's sample data).
const AuPcm *melee_audio_sample(MeleeAudio *ma, s32 fid)
{
    if (fid < 0 || fid >= MAX_FID) return NULL;
    if (ma->pcm_state[fid]) return ma->pcm_state[fid] == 1 ? &ma->pcm[fid] : NULL;
    ma->pcm_state[fid] = 2;
    const Bank *bk = NULL;
    for (u32 b = 0; b < NBANKS; b++)
        if (ma->bank[b].file && (u32)fid >= ma->bank[b].base && (u32)fid < ma->bank[b].base + ma->bank[b].count) bk = &ma->bank[b];
    if (!bk) return NULL;
    const u8 *e = bk->file + bk->entry[(u32)fid - bk->base];
    u32 nch = be_u32(e), rate = be_u32(e + 4);
    if (nch < 1 || nch > 2 || !rate) return NULL;
    const u8 *data = bk->file + bk->data_off;
    u32 dsize = bk->size > bk->data_off ? bk->size - bk->data_off : 0;
    s16 *chan[2] = { NULL, NULL };
    u32 frames = 0, loop_start = 0;
    bool loop = false;
    for (u32 c = 0; c < nch; c++) {
        const u8 *p = e + 8 + c * 0x40;   // AXPBADDR, AXPBADPCM, AXPBADPCMLOOP
        u16 loopflag = be_u16(p);
        u32 loopa = be_u32(p + 4), enda = be_u32(p + 8), cura = be_u32(p + 12);
        AuDspState st;
        for (int k = 0; k < 16; k++) st.coef[k] = be_s16(p + 16 + 2 * k);
        st.ps = (u8)be_u16(p + 50);
        st.hist1 = be_s16(p + 52);
        st.hist2 = be_s16(p + 54);
        u32 n = au_dsp_samples_between(cura, enda);
        chan[c] = malloc(sizeof(s16) * (n + 1));
        n = au_dsp_decode(data, dsize, cura, enda, &st, chan[c], n);
        if (c == 0 || n < frames) frames = n;
        if (c == 0 && loopflag && loopa >= cura && loopa <= enda) {
            loop = true;
            loop_start = au_dsp_sample_index(loopa) - au_dsp_sample_index(cura);
        }
    }
    if (!frames) {
        free(chan[0]);
        free(chan[1]);
        return NULL;
    }
    s16 *pcm = chan[0];
    if (nch == 2) {
        pcm = malloc(sizeof(s16) * 2 * frames);
        for (u32 i = 0; i < frames; i++) pcm[2 * i] = chan[0][i], pcm[2 * i + 1] = chan[1][i];
        free(chan[0]);
        free(chan[1]);
    }
    ma->pcm_data[fid] = pcm;
    ma->pcm[fid] = (AuPcm){ pcm, frames, rate, (u8)nch, loop, loop_start < frames ? loop_start : 0 };
    ma->pcm_state[fid] = 1;
    return &ma->pcm[fid];
}

u32 melee_audio_export_bank(MeleeAudio *ma, const char *ssm, AuExportFn fn, void *user)
{
    s32 b = -1;
    for (u32 i = 0; i < NBANKS && b < 0; i++)
        if (!strcmp(kSsm[i], ssm)) b = (s32)i;
    if (!ma || b < 0) return 0;
    bank_load(ma, (u32)b);
    const Bank *bk = &ma->bank[b];
    u32 n = 0;
    for (u32 k = 0; bk->file && k < bk->count; k++) {
        const AuPcm *p = melee_audio_sample(ma, (s32)(bk->base + k));
        if (!p || !p->frames) continue;
        char name[32];
        snprintf(name, sizeof name, "sample_%04u", (unsigned)(bk->base + k));
        fn(user, ssm, name, p);
        n++;
    }
    return n;
}

// ref: mp/mplib.c mpLib_803BF248: per GrKind, 20 materials of {f32 x0; s32 x4[4], x14[3], x20[4],
// x30[3], x3C[4], x4C[3]} (mpLib_80056A1C / 80056A8C / 80056AFC: x4 and x14[0] for a footstep, x20
// and x30[0] for a landing, x3C and x4C[0] for a fighter hitting the floor).
static void load_materials(MeleeAudio *ma, s32 grkind)
{
    u32 size;
    u8 *dol = melee_read_dol(&size);
    if (!dol) return;
    const u32 kTable = 0x803BF248u;   // symbols.txt: mpLib_803BF248, 0x47 rows of {GrKind, pointer}
    const u8 *row = gcdol_at(dol, size, kTable + 8u * (u32)grkind, 8);
    const u8 *arr = row ? gcdol_at(dol, size, be_u32(row + 4), 4 * 20) : NULL;
    if (row && arr && be_s32(row) == grkind) {
        for (u32 m = 0; m < 20; m++) {
            const u8 *r = gcdol_at(dol, size, be_u32(arr + 4 * m), 0x58);
            if (!r) continue;
            for (int k = 0; k < 4; k++) {
                ma->mat[m].step[k] = be_s32(r + 4 + 4 * k);
                ma->mat[m].land[k] = be_s32(r + 0x20 + 4 * k);
                ma->mat[m].bound[k] = be_s32(r + 0x3C + 4 * k);
            }
            ma->mat[m].step_flag = be_s32(r + 0x14);
            ma->mat[m].land_flag = be_s32(r + 0x30);
            ma->mat[m].bound_flag = be_s32(r + 0x4C);
        }
        ma->have_mat = true;
    }
    free(dol);
}

// ref: gr/ground.c Ground_801C24F8: the stage's row of grGroundParam.stage_params (gr/types.h
// StageParam: x4 the song, x8 the alternate, x14 the rule, x16 its chance in percent).
static void load_stage_music(MeleeAudio *ma, const char *file, s32 stkind)
{
    ma->bgm_main = ma->bgm_alt = -1;
    u32 size;
    u8 *f = melee_read_file(file, &size);
    if (!f) return;
    DataArena a;
    data_arena_init(&a, size + 0x10000);
    MeleeDat d;
    if (melee_dat_load(&a, f, size, &d)) {
        DataAddr gp = melee_dat_root(&d, "grGroundParam");
        if (gp) {
            const u8 *g = data_ptr(&a, gp);
            DataAddr rows = be_u32(g + 0xB0);
            s32 n = be_s32(g + 0xB4);
            for (s32 i = 0; rows && i < n; i++) {
                const u8 *r = data_ptr(&a, rows + 0x64 * (u32)i);
                if (be_s32(r) != stkind) continue;
                ma->bgm_main = be_s32(r + 4);
                ma->bgm_alt = be_s32(r + 8);
                ma->bgm_mode = be_s16(r + 0x14);
                ma->bgm_chance = be_s16(r + 0x16);
                break;
            }
        }
    }
    data_arena_free(&a);
    free(f);
}

s32 melee_audio_bgm_for_roll(const MeleeAudio *ma, u32 roll)
{
    if (!ma || ma->bgm_main < 0) return -1;
    // Ground_801C24F8 with arg1 = 4: the rules that need an unlock take every character and
    // trophy as unlocked (research/melee/divergences.toml melee.audio.bgm_unlocks)
    bool alt = false;
    switch (ma->bgm_mode) {
    case 1: alt = roll % 12 == 0; break;                          // HSD_Randi(0xC) == 0
    case 2: case 3: case 4: case 5: case 6: case 7:
        alt = ma->bgm_chance > (s32)(roll % 100); break;           // x16 > HSD_Randi(RANDI_MAX = 100)
    default: break;
    }
    s32 song = alt && ma->bgm_alt != -1 ? ma->bgm_alt : ma->bgm_main;
    return song >= 0 && song < (s32)SM_ARRAY_COUNT(kHps) ? song : -1;
}

const char *melee_audio_bgm_name(s32 song) { return song >= 0 && song < (s32)SM_ARRAY_COUNT(kHps) ? kHps[song] : NULL; }

// --- the .hps stream (synth.c HSD_SynthPStream*) -------------------------------------------------------
// Header: " HALPST\0", rate, channels, then 0x38 bytes per channel (coefficients at +0x10). Blocks
// from 0x80: {u32 bytes, u32 last nibble, s32 next block (-1: the end; earlier: the loop), per
// channel {u16 header, s16 hist1, s16 hist2, u16}}, then each channel's half of the bytes.

static bool hps_decode_block(MeleeHps *h)
{
    const u8 *b = h->b;
    u32 o = h->block;
    if (o + 0x20 > h->size) return false;
    u32 bytes = be_u32(b + o), last = be_u32(b + o + 4);
    u32 per = h->chans ? bytes / h->chans : 0;
    if (!per || o + 0x20 + bytes > h->size) return false;
    u32 n = au_dsp_samples_between(0, last);
    s16 *tmp = malloc(sizeof(s16) * (n + 16));
    free(h->pcm);
    h->pcm = malloc(sizeof(s16) * 2 * (n + 16));
    u32 frames = n;
    for (u32 c = 0; c < h->chans && c < 2; c++) {
        AuDspState st;
        memcpy(st.coef, h->coef[c], sizeof st.coef);
        st.ps = (u8)be_u16(b + o + 0xC + 8 * c);
        st.hist1 = be_s16(b + o + 0xE + 8 * c);
        st.hist2 = be_s16(b + o + 0x10 + 8 * c);
        u32 got = au_dsp_decode(b + o + 0x20 + per * c, per, 0, last, &st, tmp, n);
        if (got < frames) frames = got;
        for (u32 i = 0; i < got; i++) {
            h->pcm[2 * i + c] = tmp[i];
            if (h->chans == 1) h->pcm[2 * i + 1] = tmp[i];
        }
    }
    free(tmp);
    h->frames = frames;
    h->at = 0;
    return true;
}

bool melee_hps_open(MeleeHps *h, const u8 *f, u32 size, bool loop)
{
    memset(h, 0, sizeof *h);
    if (!f || size < 0x80 || memcmp(f, " HALPST", 7)) return false;
    h->b = f;
    h->size = size;
    h->rate = be_u32(f + 8);
    h->chans = be_u32(f + 12);
    if (h->chans < 1 || h->chans > 2 || !h->rate) return false;
    for (u32 c = 0; c < h->chans; c++)
        for (int k = 0; k < 16; k++) h->coef[c][k] = be_s16(f + 0x10 + 0x38 * c + 0x10 + 2 * k);
    h->block = 0x80;
    h->loop = loop;
    return true;
}

void melee_hps_close(MeleeHps *h)
{
    free(h->pcm);
    memset(h, 0, sizeof *h);
}

u32 melee_hps_read(void *user, s16 *out, u32 frames)
{
    MeleeHps *h = user;
    u32 done = 0;
    while (done < frames) {
        if (h->at >= h->frames) {
            if (!h->pcm) {
                if (!hps_decode_block(h)) return done;
            } else {
                s32 next = be_s32(h->b + h->block + 8);
                if (next < 0) return done;   // the song ends
                if (!h->loop && (u32)next <= h->block) return done;   // the loop back, not followed
                h->block = (u32)next;
                if (!hps_decode_block(h)) return done;
            }
            if (!h->frames) return done;
        }
        u32 k = h->frames - h->at;
        if (k > frames - done) k = frames - done;
        memcpy(out + 2 * done, h->pcm + 2 * h->at, sizeof(s16) * 2 * k);
        h->at += k;
        done += k;
    }
    return done;
}

bool melee_hps_length(const u8 *f, u32 size, s64 *frames, s64 *loop_start)
{
    *frames = 0;
    *loop_start = -1;
    if (!f || size < 0x80 || memcmp(f, " HALPST", 7)) return false;
    // one pass along the block chain to its end or its jump back (the loop), a second to place the jump's target
    u32 o = 0x80, target = 0;
    s64 at = 0;
    for (u32 guard = 0; o + 0x20 <= size && guard < 1000000; guard++) {
        at += au_dsp_samples_between(0, be_u32(f + o + 4));
        s32 next = be_s32(f + o + 8);
        if (next < 0) break;
        if ((u32)next <= o) {
            target = (u32)next;
            break;
        }
        o = (u32)next;
    }
    *frames = at;
    if (target) {
        s64 t = 0;
        for (u32 p = 0x80, guard = 0; p + 0x20 <= size && guard < 1000000; guard++) {
            if (p == target) {
                *loop_start = t;
                break;
            }
            t += au_dsp_samples_between(0, be_u32(f + p + 4));
            s32 next = be_s32(f + p + 8);
            if (next < 0 || (u32)next <= p) break;
            p = (u32)next;
        }
    }
    return true;
}

static void play_song(MeleeAudio *ma, s32 song)
{
    if (song < 0 || song == ma->song) return;
    char path[64];
    snprintf(path, sizeof path, "audio/%s.hps", kHps[song]);
    u32 size;
    u8 *f = melee_read_file(path, &size);   // streamed from memory; the ADPCM stays compressed
    if (!f || size < 0x80 || memcmp(f, " HALPST", 7)) {
        free(f);
        return;
    }
    melee_hps_close(&ma->hs);
    free(ma->hps);
    ma->hps = f;
    if (!melee_hps_open(&ma->hs, f, size, true)) return;
    ma->song = song;
    AuStream s = { &ma->hs, ma->hs.rate, melee_hps_read };
    au_music_play(ma->mix, &s, 1.0F, AU_RATE / 20);
}

bool melee_audio_play_song(MeleeAudio *ma, const char *song)
{
    if (!ma || !song || !ma->mix) return false;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kHps); i++) {
        if (!kHps[i] || strcmp(kHps[i], song)) continue;
        ma->song = -1;   // (play_song skips the song that already plays)
        play_song(ma, (s32)i);
        return ma->song == (s32)i;
    }
    return false;
}


// --- sound instances: the AX driver (axdriver.c) -----------------------------------------------------

enum {   // AXDriverExec's bits
    EX_PLAY = 0x1, EX_PRI = 0x2, EX_VOL = 0x4, EX_PAN = 0x8, EX_PITCH_S = 0x20, EX_PITCH_C = 0x40,
    EX_SLEEP = 0x100, EX_END = 0x200, EX_CALLER_VOL = 0x10000, EX_CALLER_PAN = 0x20000,
};

static f32 cents(s32 c)
{
    // 2^(c / 1200) (presentation code: libm is fine, but the range is small enough for a loop)
    f32 r = 1.0F;
    f32 up = 1.00057779F;   // 2^(1/1200)
    s32 n = c < 0 ? -c : c;
    f32 f = c < 0 ? 1.0F / up : up;
    f32 p = f;
    while (n) {
        if (n & 1) r *= p;
        p *= p;
        n >>= 1;
    }
    return r;
}

static u32 track_slot(MeleeAudio *ma, u32 key)
{
    for (u32 i = 0; i < 64; i++)
        if (ma->track_voice_key[i] == key) return i;
    for (u32 i = 0; i < 64; i++)
        if (!ma->track_voice_key[i] || !au_voice_alive(ma->mix, ma->track_voice[i])) {
            ma->track_voice_key[i] = key;
            ma->track_voice[i] = 0;
            return i;
        }
    return 0;
}

// The synth's key-off: the volume falls at most 3200 / 32767 per AX frame (HSD_SynthSFXVolumeEnvelope).
static u32 release_frames(const AuVoice *v)
{
    f32 level = v ? v->vol : 1.0F;
    u32 ax = (u32)(level * 32767.0F / 3200.0F) + 1;
    return ax * AX_FRAME;
}

static void voice_release(MeleeAudio *ma, u32 h)
{
    AuVoice *v = au_voice_get(ma->mix, h);
    if (v) au_voice_release(ma->mix, h, release_frames(v));
}

static f32 inst_level(const Inst *in) { return ((f32)in->vol_s / 255.0F) * ((f32)in->vol_c / 255.0F) * 0.88F; }
static f32 inst_pitch(const Inst *in) { return cents(in->pitch_s) * cents(in->pitch_c); }

static void inst_play(MeleeAudio *ma, Inst *in)
{
    const AuPcm *p = melee_audio_sample(ma, in->fid);
    if (!p) return;
    // HSD_SynthSFXPlayWithGroup: a new sample on a track keys the track's last one off
    if (in->track_key) {
        u32 s = track_slot(ma, in->track_key);
        if (ma->track_voice[s]) voice_release(ma, ma->track_voice[s]);
    }
    u8 pan = (in->flags & EX_CALLER_PAN) ? in->pan_c : in->pan_s;
    AuVoiceDesc d = { p, inst_level(in), (f32)pan / 255.0F, inst_pitch(in), (AuBus)(in->bed ? AU_BUS_MUSIC : in->bus), in->pri, in->owner, 0.0F,
                      (u32)(in - ma->inst) + 1u, 0, 0 };   // (the tag: the instance's index + 1; 0 is no adapter's)
    au_label_apply(&d, &in->why, NULL);
    u32 h = au_voice_start(ma->mix, &d);
    if (!h) return;
    if (in->bed) au_voice_get(ma->mix, h)->bed = 1;
    if (in->ducked) au_voice_duck(ma->mix, h, true);
    memmove(&in->voice[1], &in->voice[0], sizeof(u32) * (INST_VOICES - 1));
    in->voice[0] = h;
    if (in->track_key) ma->track_voice[track_slot(ma, in->track_key)] = h;
}

// ref: axdriver.c:AXDriverExec
static void inst_exec(MeleeAudio *ma, Inst *in)
{
    AuVoice *v = au_voice_get(ma->mix, in->voice[0]);
    for (u32 i = 0; i <= 9; i++) {
        u32 f = 1u << i;
        if (!(in->flags & f)) continue;
        switch (f) {
        case EX_PLAY:
            inst_play(ma, in);
            v = au_voice_get(ma->mix, in->voice[0]);
            in->flags &= 0xFFF4FF99u;   // what the start consumed (the script's pan still applies)
            break;
        case EX_PRI:
            if (v) v->priority = in->pri;
            break;
        case EX_VOL:
            if (v) v->vol = inst_level(in);
            break;
        case EX_PAN:
            if (v) v->pan = (f32)in->pan_s / 255.0F;
            break;
        case EX_PITCH_S:
        case EX_PITCH_C:
            if (v) {
                v->pitch = inst_pitch(in);
                v->step = (f32)v->pcm->rate / (f32)AU_RATE * v->pitch;
            }
            break;
        case EX_SLEEP:
            in->running = 0;
            in->flags &= ~f;
            return;
        case EX_END:
            if (in->voice[0]) voice_release(ma, in->voice[0]);
            in->running = 0;
            in->keyed_off = 1;
            in->flags &= ~f;
            return;
        default:
            break;
        }
        in->flags &= ~f;
    }
}

// ref: axdriver.c:parseWait
static u32 wait_of(u32 type, u32 w)
{
    switch (type) {
    case 0: return w & 0xFFFFFF;
    case 6: case 7: case 8: case 9: case 10: case 11: case 16: case 17: case 18: case 19: return (w >> 8) & 0xFFFF;
    case 12: case 13: return (w >> 16) & 0xFF;
    default: return 0;
    }
}

static s32 clampi(s32 v, s32 lo, s32 hi) { return v < lo ? lo : v > hi ? hi : v; }

// ref: axdriver.c:AXDriverInterp, once the AX frame counter reaches the script's next time
static void inst_interp(MeleeAudio *ma, Inst *in)
{
    for (u32 guard = 0; in->running && in->next == ma->ax_frame && guard < 512; guard++) {
        if (in->pc >= in->end) {
            in->running = 0;
            break;
        }
        u32 w = be_u32(ma->sem + 4 * in->pc), type = w >> 24;
        u32 size = wait_of(type, w);
        if (size) inst_exec(ma, in);
        if (!in->running) break;
        in->next += (s32)size;
        switch (type) {
        case 1: in->flags |= EX_PLAY; in->fid = (u16)w; break;
        case 2:
            in->loop = (u16)w;
            if (!in->loop) in->loop_inf = 1;
            break;
        case 3:
            if (in->loop_inf || in->loop) {
                in->pc -= w & 0xFFFFFF;
                in->loop--;
            }
            break;
        case 4: in->flags |= EX_PRI; in->pri = (u8)w; break;
        case 5: in->flags |= EX_PRI; in->pri = (u8)clampi(in->pri + (s8)(u8)w, 5, 0x1C); break;
        case 6: in->flags |= EX_VOL; in->vol_s = (u8)w; break;
        case 7: in->flags |= EX_VOL; in->vol_s = (u8)clampi(in->vol_s + (s8)(u8)w, 0, 0xFF); break;
        case 8: in->flags |= EX_PAN; in->pan_s = (u8)w; break;
        case 9: in->flags |= EX_PAN; in->pan_s = (u8)clampi(in->pan_s + (s8)(u8)w, 0, 0xFF); break;
        case 12: in->flags |= EX_PITCH_S; in->pitch_s = (s16)(u16)w; break;
        case 13: in->flags |= EX_PITCH_S; in->pitch_s = (s16)clampi(in->pitch_s + (s16)(u16)w, -0x2A30, 0x960); break;
        case 14: in->flags |= EX_SLEEP; inst_exec(ma, in); return;
        case 15: in->flags |= EX_END; inst_exec(ma, in); return;
        default: break;   // 10/11 (unused field), 16-21 (aux sends: no reverb here), 0xFD (a tag)
        }
        in->pc++;
    }
}

static bool inst_alive(const MeleeAudio *ma, const Inst *in)
{
    if (in->running) return true;
    for (u32 k = 0; k < INST_VOICES; k++)
        if (in->voice[k] && au_voice_alive(ma->mix, in->voice[k])) return true;
    return false;
}

// Sound objects (lbAudioAx_800263E8, fn_800262A0 each game frame; here each AX frame, at the
// same rate): mode 0 and 3 pan by the owner across the screen, 1/2/4-7 sweep between the two pans.
static void inst_object(MeleeAudio *ma, Inst *in)
{
    AuVoice *v = au_voice_get(ma->mix, in->voice[0]);
    if (!v) return;
    f32 pan = 64.0F;
    u32 frame = in->obj_frames / 3;   // ~ game frames (16.7 ms) from AX frames (5 ms)
    switch (in->obj_mode) {
    case 0: case 3: {   // fn_800251EC: left or right of the camera's centre, scaled to that side's pan
        s32 e = in->owner;
        if (e >= 0 && e < AU_MAX_ENTITIES && ma->mix->ent_known[e]) {
            f32 x = ma->mix->ent_x[e];
            if (x > 0.0F && in->obj_pr > 64) pan = 64.0F + (f32)(in->obj_pr - 64) * x;
            else if (x < 0.0F && in->obj_pl < 64) pan = 64.0F - (f32)(64 - in->obj_pl) * -x;
        }
        break;
    }
    case 1: case 2: case 4: case 5: case 6: case 7: {   // calcPan
        u32 end = in->obj_end ? in->obj_end : 1, cur = frame > end ? end : frame;
        s32 l = in->obj_pl, r = in->obj_pr;
        f32 p = l == r ? 64.0F : (l <= r ? (f32)l + (f32)cur * (f32)(r - l) / (f32)end : (f32)r + (f32)cur * (f32)(l - r) / (f32)end);
        p = p < 0.0F ? 0.0F : p > 127.0F ? 127.0F : p;
        if (in->obj_mode != 6 && in->obj_mode != 7 && in->obj_dir < 0) p = 127.0F - p;
        if (in->obj_mode == 7) p = 127.0F - p;
        pan = p;
        break;
    }
    default: break;
    }
    v->pan = pan * 2.0F / 255.0F;   // lbAudioAx_80024B1C doubles it
    in->obj_frames++;
}

static void ax_tick(void *user)
{
    MeleeAudio *ma = user;
    ma->ax_frame++;
    for (u32 i = 0; i < MAX_INST; i++) {
        Inst *in = &ma->inst[i];
        if (!in->active) continue;
        if (in->next < 0) in->next = ma->ax_frame;   // x30 = -1: the first callback runs it
        if (in->running) inst_interp(ma, in);
        if (in->obj) inst_object(ma, in);
        if (!inst_alive(ma, in)) in->active = 0;
    }
}

static Inst *inst_new(MeleeAudio *ma)
{
    Inst *best = NULL;
    for (u32 i = 0; i < MAX_INST; i++) {
        Inst *in = &ma->inst[i];
        if (!in->active) return in;
        if (!in->running && (!best || in->key_tick < best->key_tick)) best = in;
    }
    if (best) {   // full (the driver's 0x60 virtual voices): the oldest sleeping one gives way
        for (u32 k = 0; k < INST_VOICES; k++) voice_release(ma, best->voice[k]);
        best->active = 0;
    }
    return best;
}

// Start a sound as HSD_AudioSFXStartParam does (vol and pan are the caller's 0..127, doubled).
static Inst *start(MeleeAudio *ma, const FxInst *fi, s32 id, u32 vol, u32 pan, u32 track_key, s32 pitch, u8 bus)
{
    u32 pc, end;
    if (!script_of(ma, id, &pc, &end)) return NULL;
    bank_load(ma, (u32)id / 10000);
    Inst *in = inst_new(ma);
    if (!in) return NULL;
    memset(in, 0, sizeof *in);
    in->active = in->running = 1;
    in->id = (u32)id;
    in->pc = pc;
    in->end = end;
    in->next = -1;
    in->vol_s = 0xFF;
    in->vol_c = (u8)clampi((s32)vol * 2, 0, 0xFF);
    in->pan_s = 0x80;
    in->pan_c = (u8)clampi((s32)pan * 2, 0, 0xFF);
    in->pitch_c = (s16)clampi(pitch, -0x4B0, 0x4B0);   // lbAudioAx_80024B94
    in->pri = 5;
    in->flags = EX_CALLER_VOL | EX_CALLER_PAN | (pitch ? EX_PITCH_C : 0);
    in->track_key = track_key;
    in->owner = fi->ev.entity;
    in->bus = bus;
    in->key_tick = fi->tick;
    in->key_seq = fi->ev.seq;
    in->cause = fi->user;
    in->why = ma->why;
    in->why.id = (u32)id;
    return in;
}

static u32 owner_track_key(s32 entity, u32 base) { return 0x1000000u | ((u32)(entity & 0xFFFF) << 8) | (base & 0xFF); }

// A presentation-local roll, keyed by the event so a resim's re-emission picks the same.
static u32 event_hash(const FxInst *fi)
{
    u32 h = (u32)fi->tick * 2654435761u ^ (u32)fi->ev.entity * 40503u ^ fi->ev.seq * 97u;
    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    return h;
}

s32 melee_audio_step_ids(const MeleeAudio *ma, const u32 *a, s32 *out, s32 max)
{
    s32 n = 0;
    u32 kind = (a[MSFX_EXTRA] >> 8) & 3, cmd_flag = (a[MSFX_EXTRA] >> 10) & 1, mat = a[MSFX_EXTRA] & 0xFF;
    if (kind == 2) {   // ftCo_800976A4: the floor's thud of the tier, and (by its flag) the common one
        u32 tier = a[MSFX_EXTRA2] & 3;
        s32 flag = 1;
        if (ma && ma->have_mat && mat < 20 && ma->mat[mat].bound[0] != -1) {
            if (n < max) out[n++] = ma->mat[mat].bound[tier];
            flag = ma->mat[mat].bound_flag;
        }
        if (flag && n < max) out[n++] = 9 + (s32)tier;   // ftCo_DownBound_SfxIds
        return n;
    }
    s32 own = (s32)a[MSFX_ID], sp64 = -1, sp60 = 1;
    if (ma && ma->have_mat && mat < 20) {   // ref: ft_081B.c:ft_80084A80
        const s32 *ids = kind ? ma->mat[mat].land : ma->mat[mat].step;
        if (ids[0] != -1) {
            sp64 = ids[0];
            sp60 = kind ? ma->mat[mat].land_flag : ma->mat[mat].step_flag;
        }
    }
    if (kind == 0) {        // ftAction_80072CD8
        if (sp64 != -1 && n < max) out[n++] = sp64;
        if (sp60 && n < max) out[n++] = own;
    } else {                // ftAction_80072E4C
        if (!cmd_flag && sp64 != -1 && n < max) out[n++] = sp64;
        if (sp60) {
            if (n < max) out[n++] = 0x46;
            if (!cmd_flag && n < max) out[n++] = own;
        }
    }
    return n;
}

// --- the fx hooks ------------------------------------------------------------------------------------

static bool want(void *self, const SimEvent *ev)
{
    (void)self;
    return ev->game == SM_GAME_MELEE && (ev->kind == MELEE_EV_SFX || ev->kind == MELEE_EV_SFX_STOP || ev->kind == MELEE_EV_BGM ||
                                         ev->kind == SM_EV_NARRATE);
}

// The narrator's sound id for a call (sm_start.h SmCall; nr_name.ssm, bank 51, and nr_vs.ssm, bank 5), -1 none.
// ref: melee if/if_2F6E.c:ifStatus_803F9628 (Ready 0x7C85D, GO 0x7C857, GAME 0x7C855, TIME 0x7C860, Sudden
// Death 0xC351); gm/gmvs.c the timer's last seconds (Three 0x7C85F, Two 0x7C862, One 0x7C858);
// gm/gmresultplayer.c (the winner is 0xC355, no contest 0xC350)
s32 melee_audio_call_id(s32 call)
{
    switch (call) {
    case SM_CALL_READY: return 0x7C85D;
    case SM_CALL_3: return 0x7C85F;
    case SM_CALL_2: return 0x7C862;
    case SM_CALL_1: return 0x7C858;
    case SM_CALL_GO: return 0x7C857;
    case SM_CALL_GAME: return 0x7C855;
    case SM_CALL_TIME: return 0x7C860;
    case SM_CALL_SUDDEN_DEATH: return 0xC351;
    case SM_CALL_WINNER_IS: return 0xC355;
    case SM_CALL_NO_CONTEST: return 0xC350;
    default: return -1;
    }
}

// The narrator's name for a fighter kind (kMeleeFighters index): its sound id in nr_name.ssm, -1 none. The ids are
// gm_80168C5C's by CharacterKind (the select screen's call, and the results' winner after "The winner is...":
// fn_80168E54, Zelda and Sheik by the form the winner ended in); the wireframes, Sandbag and Crazy Hand have none.
// ref: melee gm/gm_1601.c:gm_80168C5C, fn_80168E54; mn/mncharsel.c; gm/gmresultplayer.c
s32 melee_audio_name_id(s32 kind)
{
    static const struct { const char *kind; s32 id; } kNames[] = {
        { "captain", 0x7C830 },   { "donkey", 0x7C831 },  { "fox", 0x7C835 },     { "gamewatch", 0x7C83A },
        { "kirby", 0x7C83F },     { "koopa", 0x7C840 },   { "link", 0x7C842 },    { "luigi", 0x7C844 },
        { "mario", 0x7C845 },     { "mars", 0x7C846 },    { "mewtwo", 0x7C848 },  { "ness", 0x7C84A },
        { "peach", 0x7C84B },     { "pikachu", 0x7C84D }, { "popo", 0x7C83B },    { "nana", 0x7C83B },
        { "purin", 0x7C83D },     { "samus", 0x7C84E },   { "yoshi", 0x7C84F },   { "zelda", 0x7C851 },
        { "seak", 0x7C850 },      { "falco", 0x7C834 },   { "clink", 0x7C843 },   { "drmario", 0x7C832 },
        { "emblem", 0x7C83C },    { "pichu", 0x7C84C },   { "ganon", 0x7C836 },   { "masterhand", 0x7C849 },
        { "gkoopa", 0x7C838 },
    };
    if (kind < 0 || kind >= (s32)(sizeof kMeleeFighters / sizeof kMeleeFighters[0])) return -1;
    for (u32 i = 0; i < sizeof kNames / sizeof kNames[0]; i++)
        if (!strcmp(kNames[i].kind, kMeleeFighters[kind].name)) return kNames[i].id;
    return -1;
}

// SM_EV_NARRATE: the call, as lbAudioAx_800237A8(id, 0x7F, 0x40) plays it (no track: nothing cuts it); a name as
// lbAudioAx_800243F4 does (the same level, centred)
static void spawn_narrate(MeleeAudio *ma, FxInst *fi)
{
    const SimEvent *ev = &fi->ev;
    s32 id = ev->args[0] != SM_CALL_NAME ? melee_audio_call_id((s32)ev->args[0])
             : ev->nargs >= 3 && ev->args[1] == SM_GAME_MELEE ? melee_audio_name_id((s32)ev->args[2]) : -1;
    if (id < 0) return;
    fi->user = ++ma->next_cause;
    au_cause_take(&ma->why, &kMeleeLabels, ev, AU_LABEL_NARRATOR, (u32)id, -1, 0, -1);
    start(ma, fi, id, 0x7F, 0x40, 0, 0, AU_BUS_VOICE);
}

// A stage's background bed: a long loop the stage starts as it loads, under the whole match (Jungle Japes' jungle,
// grGarden_80202B70 / 80202C24). The game balances it against its music on its own sound channels (lbAudioAx.c fn_80024654:
// the stage sounds' channels at 0.88 of the music's level); the app turns the games' music down to a common loudness
// (au_musnorm.h) and has its own MUSIC volume, which left the bed some 10 dB too loud over the music. On the music bus,
// with the music's normalisation (AuVoice.bed), it keeps the game's balance; the stage's one-shots (the Klaptrap's
// chomps, the river's splash) stay sound effects.
static bool is_bed(s32 id) { return id == 410003 || id == 410004; }

// The track key and bus of a play (0: no track).
static void play_route(const FxInst *fi, u32 track, u32 flags, u32 *key, u8 *bus)
{
    *key = 0;
    if (flags & MSFX_F_OWNER) *key = owner_track_key(fi->ev.entity, track);
    else if ((flags & MSFX_F_SHARED) && track) *key = 0x2000000u | track;
    *bus = (flags & MSFX_F_VOICE) ? AU_BUS_VOICE : AU_BUS_SFX;
}

// ft_PlaySFX's roll for an id it resolves itself (footsteps: melee_sound.c rolls the rest in the sim)
static s32 step_pitch(const FxInst *fi, s32 id, u32 k)
{
    if (id < 332 || id > 370) return 0;
    return (s32)((event_hash(fi) >> (8 * k)) % 200u) - 100;
}

static void spawn_sfx(MeleeAudio *ma, FxInst *fi)
{
    const u32 *a = fi->ev.args;
    u32 flags = a[MSFX_FLAGS];
    fi->user = ++ma->next_cause;
    if (flags & MSFX_F_HIT)
        au_cause_take(&ma->why, &kMeleeLabels, &fi->ev, AU_HINT_HIT, a[MSFX_ID], melee_label_hit_level((s32)a[MSFX_ID]), 3, -1);
    else if (flags & MSFX_F_STEP)   // (MSFX_EXTRA's kind: 0 a footstep, 1 a landing, 2 a bound)
        au_cause_take(&ma->why, &kMeleeLabels, &fi->ev, ((a[MSFX_EXTRA] >> 8) & 3) == 0 ? AU_LABEL_STEP : AU_LABEL_LAND, a[MSFX_ID], -1, 0, -1);
    else
        au_cause_take(&ma->why, &kMeleeLabels, &fi->ev, (flags & MSFX_F_VOICE) ? AU_LABEL_VOICE : 0, a[MSFX_ID], -1, 0, -1);
    if (flags & MSFX_F_STEP) {   // behaviour in MSFX_TRACK: ftAction_80071B50 of the resolved ids
        s32 ids[4];
        s32 n = melee_audio_step_ids(ma, a, ids, 4);
        u32 beh = a[MSFX_TRACK];
        static const u8 kPlay[7] = { 0, MSFX_TR_SWING, MSFX_TR_VOICE, MSFX_TR_42, MSFX_TR_4E, MSFX_TR_5A, MSFX_TR_2A };
        for (s32 k = 0; k < n; k++) {
            bool plain = ids[k] == 0x46 || beh == 0 || beh > 6;
            u32 key = plain ? 0 : owner_track_key(fi->ev.entity, kPlay[beh]);
            u32 vol = ids[k] == 0x46 ? 0x7F : a[MSFX_VOL], pan = ids[k] == 0x46 ? 0x40 : a[MSFX_PAN];
            start(ma, fi, ids[k], vol, pan, key, plain ? step_pitch(fi, ids[k], (u32)k) : 0,
                  !plain && beh == 2 ? AU_BUS_VOICE : AU_BUS_SFX);
        }
        return;
    }
    u32 key;
    u8 bus;
    play_route(fi, a[MSFX_TRACK], flags, &key, &bus);
    Inst *in = start(ma, fi, (s32)a[MSFX_ID], a[MSFX_VOL], a[MSFX_PAN], key, (s32)a[MSFX_PITCH], bus);
    if (in && fi->ev.entity < 0 && is_bed((s32)a[MSFX_ID])) in->bed = 1;
    if (in && (flags & MSFX_F_POSITIONAL)) {
        u32 x = a[MSFX_EXTRA];
        in->obj = 1;
        in->obj_mode = (u8)(x >> 24);
        in->obj_pl = (u8)(x >> 16);
        in->obj_pr = (u8)(x >> 8);
        in->obj_dir = (x & 1) ? 1 : -1;
        in->obj_end = a[MSFX_EXTRA2];
    }
}

static bool older(const Inst *in, const FxInst *stop)
{
    return in->key_tick < stop->tick || (in->key_tick == stop->tick && in->key_seq < stop->ev.seq);
}

static void spawn_stop(MeleeAudio *ma, FxInst *fi)
{
    u32 mask = fi->ev.args[0], sflags = fi->ev.args[1];
    Stop *st = NULL;
    for (u32 i = 0; i < MAX_STOPS && !st; i++)
        if (!ma->stop[i].active) st = &ma->stop[i];
    if (!st) return;
    memset(st, 0, sizeof *st);
    st->active = 1;
    st->cause = fi->user = ++ma->next_cause;
    for (u32 i = 0; i < MAX_INST; i++) {
        Inst *in = &ma->inst[i];
        if (!in->active || in->owner != fi->ev.entity || !in->track_key || !older(in, fi)) continue;
        if ((in->track_key >> 24) != 1) continue;   // the owner's own tracks only
        u32 base = in->track_key & 0xFF;
        s32 bit = melee_sfx_track_bit(base);
        if (base == 0xF1 || base == 0xF2) bit = (s32)(base - 0xF1 + 8);   // an item's slots
        bool hit = (sflags & MSTOP_ALL) || (bit >= 0 && (mask & (1u << bit)));
        if (!hit) continue;
        in->ducked++;
        for (u32 k = 0; k < INST_VOICES; k++) au_voice_duck(ma->mix, in->voice[k], true);
        st->inst[st->n++] = (u16)i;
    }
    if (sflags & MSTOP_ALL)   // and the owner's sound objects (lbAudioAx_80026510)
        for (u32 i = 0; i < MAX_INST; i++) {
            Inst *in = &ma->inst[i];
            if (!in->active || !in->obj || in->track_key || in->owner != fi->ev.entity || !older(in, fi)) continue;
            in->ducked++;
            for (u32 k = 0; k < INST_VOICES; k++) au_voice_duck(ma->mix, in->voice[k], true);
            st->inst[st->n++] = (u16)i;
        }
}

static Stop *stop_of(MeleeAudio *ma, u32 cause)
{
    for (u32 i = 0; i < MAX_STOPS; i++)
        if (ma->stop[i].active && ma->stop[i].cause == cause) return &ma->stop[i];
    return NULL;
}

static void spawn(void *self, FxInst *fi)
{
    MeleeAudio *ma = self;
    switch (fi->ev.kind) {
    case MELEE_EV_SFX: spawn_sfx(ma, fi); break;
    case MELEE_EV_SFX_STOP: spawn_stop(ma, fi); break;
    case MELEE_EV_BGM: play_song(ma, melee_audio_bgm_for_roll(ma, fi->ev.args[0])); break;
    case SM_EV_NARRATE: spawn_narrate(ma, fi); break;
    default: break;
    }
}

static void cancel(void *self, FxInst *fi)
{
    MeleeAudio *ma = self;
    if (!fi->user) return;
    if (fi->ev.kind == MELEE_EV_SFX || fi->ev.kind == SM_EV_NARRATE) {   // a mispredicted sound: 2 ms out, and its script stops
        for (u32 i = 0; i < MAX_INST; i++) {
            Inst *in = &ma->inst[i];
            if (!in->active || in->cause != fi->user) continue;
            for (u32 k = 0; k < INST_VOICES; k++) au_voice_cancel(ma->mix, in->voice[k]);
            in->active = 0;
        }
    } else if (fi->ev.kind == MELEE_EV_SFX_STOP) {   // a mispredicted stop: its sounds come back
        Stop *st = stop_of(ma, fi->user);
        if (!st) return;
        for (u32 k = 0; k < st->n; k++) {
            Inst *in = &ma->inst[st->inst[k]];
            if (!in->active || !in->ducked) continue;
            in->ducked--;
            for (u32 j = 0; j < INST_VOICES; j++) au_voice_duck(ma->mix, in->voice[j], false);
        }
        st->active = 0;
    }
}

static void final(void *self, FxInst *fi)
{
    MeleeAudio *ma = self;
    if (fi->ev.kind != MELEE_EV_SFX_STOP || !fi->user) return;
    Stop *st = stop_of(ma, fi->user);
    if (!st) return;
    for (u32 k = 0; k < st->n; k++) {   // HSD_AudioSFXKeyOffTrack: key off, the script stops
        Inst *in = &ma->inst[st->inst[k]];
        if (!in->active) continue;
        for (u32 j = 0; j < INST_VOICES; j++) {
            au_voice_duck(ma->mix, in->voice[j], false);
            voice_release(ma, in->voice[j]);
        }
        in->running = 0;
        in->keyed_off = 1;
        if (in->ducked) in->ducked--;
    }
    st->active = 0;
}

static void destroy(void *self) { melee_audio_destroy(self); }

// The song for its loudness measure (au_musnorm.h): a fresh .hps reader, unlooped, over the caller's copy.
static void *hps_measure_open(const u8 *b, size_t n, AuStream *s)
{
    MeleeHps *h = calloc(1, sizeof *h);
    if (!h || n > 0xFFFFFFFFu || !melee_hps_open(h, b, (u32)n, false)) {
        free(h);
        return NULL;
    }
    *s = (AuStream){ h, h->rate, melee_hps_read };
    return h;
}

static void hps_measure_close(void *h)
{
    melee_hps_close(h);
    free(h);
}

static bool music(void *self, AuMusicSource *out)
{
    MeleeAudio *ma = self;
    if (ma->song < 0 || !ma->hps || !ma->mix->music_on || ma->mix->music.user != &ma->hs) return false;
    *out = (AuMusicSource){ "melee", kHps[ma->song], melee_source(), ma->hps, ma->hs.size, ma->mix->music_vol,
                            hps_measure_open, hps_measure_close };
    return true;
}

static bool cue_song(void *self, const char *song) { return melee_audio_play_song(self, song); }

// A voice's cause: its instance's (the tag is the instance's index + 1, so the frontend's own voices, tag 0, are no instance's; a reused
// instance's voices still playing take the new cause: rare).
static u32 voice_cause(void *self, u32 tag)
{
    MeleeAudio *ma = self;
    return tag >= 1 && tag <= MAX_INST ? ma->inst[tag - 1].cause : 0;
}

AuGame melee_audio_game(MeleeAudio *ma)
{
    AuGame g = { ma, want, spawn, cancel, final, destroy, music, cue_song, voice_cause, NULL };
    return g;
}

s32 melee_audio_active(const MeleeAudio *ma)
{
    s32 n = 0;
    for (u32 i = 0; i < MAX_INST; i++) n += ma->inst[i].active;
    return n;
}

// ref: the AX's 64 voices, the lowest priority giving way (AXAcquireVoice(priority + 1, ...))
static const AuPolicy kPolicy = { 64, au_policy_lowest };

MeleeAudio *melee_audio_create(AuMixer *mix, const MeleeAudioSetup *setup)
{
    MeleeAudio *ma = calloc(1, sizeof *ma);
    ma->mix = mix;
    ma->song = -1;
    ma->stage = -1;
    ma->sem = load("audio/us/smash2.sem", &ma->sem_size);
    if (!ma->sem || !parse_sem(ma)) {
        fprintf(stderr, "melee audio: no audio/us/smash2.sem; Melee plays silent\n");
        melee_audio_destroy(ma);
        return NULL;
    }
    bank_load(ma, 0);   // main.ssm, as lbAudioAx_80027AB0 keeps it resident
    if (setup && setup->stage) {   // the narrator's banks (the countdown's calls: melee_audio_call_id) for a Melee stage
        bank_load(ma, 51);   // nr_name
        bank_load(ma, 5);    // nr_vs
    }
    for (s32 i = 0; setup && i < setup->nfighters; i++) {
        s32 k = setup->fighter_kinds[i];
        if (k < 0 || k >= (s32)SM_ARRAY_COUNT(kMeleeFighters)) continue;
        for (u32 j = 0; j < SM_ARRAY_COUNT(kFighterSsm); j++) {
            if (strcmp(kFighterSsm[j].fighter, kMeleeFighters[k].name)) continue;
            for (u32 b = 0; b < NBANKS; b++)
                if (!strcmp(kSsm[b], kFighterSsm[j].ssm)) bank_load(ma, b);
        }
    }
    for (s32 i = 0; setup && setup->stage && i < (s32)SM_ARRAY_COUNT(kStage); i++)
        if (!strcmp(kStage[i].name, setup->stage)) ma->stage = i;
    if (ma->stage >= 0) {
        load_materials(ma, kStage[ma->stage].grkind);
        load_stage_music(ma, kStage[ma->stage].file, kStage[ma->stage].stkind);
    }
    au_mix_set_policy(mix, &kPolicy);
    au_mix_add_ticker(mix, AX_FRAME, ax_tick, ma);
    return ma;
}

void melee_audio_set_song(MeleeAudio *ma, const char *song)
{
    for (s32 i = 0; ma && song && i < (s32)SM_ARRAY_COUNT(kHps); i++)
        if (!strcmp(kHps[i], song)) {
            ma->bgm_main = i, ma->bgm_alt = -1, ma->bgm_mode = 0;
            return;
        }
    if (ma && song) fprintf(stderr, "melee audio: no song %s\n", song);
}

void melee_audio_destroy(MeleeAudio *ma)
{
    if (!ma) return;
    if (ma->mix) {
        au_mix_remove_tickers(ma->mix, ma);
        au_voice_kill_adapters(ma->mix);   // their PCM is ours (the frontend's kept voices, au_mix.h, aren't)
        ma->mix->music.read = NULL;   // and so is the stream's
        ma->mix->music_on = false;
    }
    for (u32 i = 0; i < NBANKS; i++) {
        free(ma->bank[i].file);
        free(ma->bank[i].entry);
    }
    for (u32 i = 0; i < MAX_FID; i++) free(ma->pcm_data[i]);
    melee_hps_close(&ma->hs);
    free(ma->hps);
    free(ma->sem);
    free(ma);
}
