// selpicksx.c — see selpicksx.h.
#include "selpicksx.h"

#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "au_game.h"
#include "au_wav.h"
#include "brawl_audio.h"
#include "brawl_sound.h"
#include "manifest.h"
#include "melee_audio.h"
#include "melee_sound.h"
#include "sm4sh_audio.h"
#include "sm4sh_fighters.h"
#include "sm4sh_fs.h"
#include "sm4sh_game.h"
#include "sm4sh_sound.h"
#include "sm_cache.h"
#include "sm_lock.h"
#include "ssb64_audio.h"
#include "ssb64_sound.h"
#include "uisndx.h"
#include "ult_audio.h"
#include "ult_fighters.h"

#define MAX_NAMES 256
#define MAX_SECONDS 6

static void safe(const char *in, char *out, size_t n)
{
    size_t k = 0;
    for (; *in && k + 1 < n; in++) out[k++] = (isalnum((unsigned char)*in) || *in == '_' || *in == '-' || *in == '.') ? *in : '_';
    out[k] = 0;
}

static bool dir_of(s32 game, char *out, size_t n)
{
    char rel[96];
    snprintf(rel, sizeof rel, "%s/sysaudio/picks", kManifestGameKeys[game]);
    return sm_cache_path(out, n, rel) != NULL;
}

bool selpicksx_path(s32 game, const char *name, char *out, size_t n)
{
    char d[1100], s[200];
    if (game < 0 || game >= MGAME_COUNT || !dir_of(game, d, sizeof d)) return false;
    safe(name, s, sizeof s);
    snprintf(out, n, "%s/%s.wav", d, s);
    return true;
}

bool selpicksx_failed(s32 game, const char *name)
{
    char d[1100], p[1200], line[256];
    if (game < 0 || game >= MGAME_COUNT || !dir_of(game, d, sizeof d)) return false;
    snprintf(p, sizeof p, "%s/failed.txt", d);
    FILE *f = fopen(p, "r");
    bool hit = false;
    while (f && !hit && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        hit = !strcasecmp(line, name);
    }
    if (f) fclose(f);
    return hit;
}

// --- writing a clip -----------------------------------------------------------------------------------------------

typedef struct Job {
    s32 game;
    const char *names[MAX_NAMES];
    const char *paths[MAX_NAMES];   // where each goes (NULL: the picks' file, selpicksx_path)
    const char *banks[MAX_NAMES];   // Smash 4 / Ultimate: its bank (NULL or "": found by name)
    f32 peak[MAX_NAMES];            // its own peak before levelling, 0..1
    bool done[MAX_NAMES];
    u32 n, written;
    FILE *log;
} Job;

// A bank path's file name without ".nus3bank" is `group` (the exporters' name of the bank).
static bool bank_is(const char *path, const char *group)
{
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    const char *dot = strstr(base, ".nus3bank");
    size_t n = dot ? (size_t)(dot - base) : strlen(base);
    return strlen(group) == n && !strncasecmp(base, group, n);
}

// The entry that wants sound `name` of bank `group`: one that names its bank takes it from that bank only (a costume's
// bank holds another recording under the same name: Wii Fit Trainer's snd_vc_Wiifit_c01, vc_wiifit_c01).
static s32 want(const Job *j, const char *group, const char *name)
{
    for (u32 i = 0; i < j->n; i++)
        if (!j->done[i] && !strcasecmp(j->names[i], name) && (!group || !j->banks[i] || !j->banks[i][0] || bank_is(j->banks[i], group))) return (s32)i;
    return -1;
}

// Cut leading silence (keeping 20 ms), at most MAX_SECONDS, peak to 0.7: what the picker's MP3s are (encode()).
static bool put(Job *j, s32 i, const AuPcm *pcm)
{
    if (!pcm || !pcm->frames || !pcm->rate || pcm->channels < 1 || pcm->channels > 2) return false;
    u32 ch = pcm->channels, first = 0, last = pcm->frames;
    s32 pk = 0;
    for (u32 f = 0; f < pcm->frames; f++)
        for (u32 c = 0; c < ch; c++) {
            s32 v = pcm->data[f * ch + c];
            v = v < 0 ? -v : v;
            if (v > pk) pk = v;
        }
    if (pk < 130) return false;   // (silent)
    while (first < pcm->frames) {
        s32 v = 0;
        for (u32 c = 0; c < ch; c++) {
            s32 a = pcm->data[first * ch + c];
            v = v > (a < 0 ? -a : a) ? v : (a < 0 ? -a : a);
        }
        if (v > 58) break;   // -55 dB
        first++;
    }
    u32 keep = pcm->rate / 50;
    first = first > keep ? first - keep : 0;
    if (last - first > pcm->rate * MAX_SECONDS) last = first + pcm->rate * MAX_SECONDS;
    f32 gain = 0.7F * 32768.0F / (f32)pk;
    gain = gain < 0.25F ? 0.25F : gain > 12.0F ? 12.0F : gain;
    size_t n = (size_t)(last - first) * ch;
    s16 *d = malloc(n * sizeof(s16));
    if (!d) return false;
    for (size_t k = 0; k < n; k++) {
        f32 v = (f32)pcm->data[(size_t)first * ch + k] * gain;
        d[k] = (s16)(v > 32767.0F ? 32767.0F : v < -32768.0F ? -32768.0F : v);
    }
    char dir[1100], path[1300];
    bool ok = false;
    if (j->paths[i]) {
        snprintf(dir, sizeof dir, "%s", j->paths[i]);
        char *sl = strrchr(dir, '/');
        if (sl) *sl = 0;
        ok = (!sl || sm_cache_mkdirs(dir)) && au_wav_write_s16(j->paths[i], d, last - first, ch, pcm->rate);
    } else if (dir_of(j->game, dir, sizeof dir) && sm_cache_mkdirs(dir) && selpicksx_path(j->game, j->names[i], path, sizeof path))
        ok = au_wav_write_s16(path, d, last - first, ch, pcm->rate);
    if (ok) j->peak[i] = (f32)pk / 32768.0F;
    free(d);
    if (ok) {
        j->done[i] = true;
        j->written++;
    }
    return ok;
}

static void export_cb(void *user, const char *group, const char *name, const AuPcm *pcm)
{
    Job *j = user;
    s32 i = want(j, j->game == MGAME_SM4SH || j->game == MGAME_ULTIMATE ? group : NULL, name);
    if (i >= 0) put(j, i, pcm);
}

// --- where a Smash 4 / Ultimate name lives ------------------------------------------------------------------------

static bool source_of(s32 game, const char *name, char *bank, size_t n)
{
    char p[1200], line[1024];
    if (!sm_cache_path(p, sizeof p, "clippicker/sources.tsv")) return false;
    FILE *f = fopen(p, "r");
    bool hit = false;
    while (f && !hit && fgets(line, sizeof line, f)) {
        char *g = strtok(line, "\t\r\n"), *nm = strtok(NULL, "\t\r\n"), *b = strtok(NULL, "\t\r\n");
        if (g && nm && b && !strcmp(g, kManifestGameKeys[game]) && !strcasecmp(nm, name)) {
            snprintf(bank, n, "%s", b);
            hit = true;
        }
    }
    if (f) fclose(f);
    return hit;
}

typedef struct Banks {
    char path[8][128];
    u32 n;
    const char *prefix;
} Banks;

static void add_bank(Banks *b, const char *p)
{
    for (u32 i = 0; i < b->n; i++)
        if (!strcmp(b->path[i], p)) return;
    if (b->n < 8) snprintf(b->path[b->n++], 128, "%s", p);
}

static void fighter_banks(const char *path, u32 size, u32 flags, void *user)
{
    (void)size, (void)flags;
    Banks *b = user;
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    if (!strncasecmp(base, b->prefix, 7) && strstr(base, ".nus3bank") && !strstr(base, "_ouen")) add_bank(b, path);
}

// Smash 4: the bank(s) a tone may be in: the sidecar's, the common bank, the fighter's own banks by the name's prefix
static void sm4sh_banks(const char *name, Banks *b)
{
    char bank[160];
    if (source_of(MGAME_SM4SH, name, bank, sizeof bank)) {
        add_bank(b, bank);
        return;
    }
    if (!strncasecmp(name, "snd_se_common_", 14)) {
        add_bank(b, "sound/se/snd_se_joucyu.nus3bank");
        return;
    }
    if (strncasecmp(name, "snd_vc_", 7) && strncasecmp(name, "snd_se_", 7)) return;
    char tok[48];
    size_t k = 0;
    for (const char *c = name + 7; *c && *c != '_' && k + 1 < sizeof tok; c++) tok[k++] = (char)tolower((unsigned char)*c);
    tok[k] = 0;
    Sm4shFs *fs = sm4sh_loader_fs();
    b->prefix = name;   // "snd_vc_" or "snd_se_"
    for (s32 kind = 0; fs && kind < SM4SH_NKINDS_V117 && k >= 3; kind++) {
        const char *kn = kSm4shKindNamesV117[kind];
        size_t l = strlen(kn), m = l < k ? l : k;
        if (m < 3 || strncasecmp(kn, tok, m)) continue;
        char prefix[96];
        snprintf(prefix, sizeof prefix, "fighter/%s/sound/", kn);
        sm_lock(SM_GAME_SM4SH);
        sm4sh_fs_walk_prefix(fs, prefix, fighter_banks, b);
        sm_unlock(SM_GAME_SM4SH);
    }
}

// Ultimate: the sidecar's, se_common, the fighter's (the longest kind the name starts with)
static void ult_banks(const char *name, Banks *b)
{
    char bank[160];
    if (source_of(MGAME_ULTIMATE, name, bank, sizeof bank)) {
        add_bank(b, bank);
        return;
    }
    if (!strncasecmp(name, "se_common_", 10)) {
        add_bank(b, "sound/bank/common/se_common");
        return;
    }
    bool vc = !strncasecmp(name, "vc_", 3);
    if (!vc && strncasecmp(name, "se_", 3)) return;
    s32 best = -1;
    size_t bl = 0;
    for (s32 k = 0; k < ULT_NKINDS; k++) {
        size_t l = strlen(kUltKindNames[k]);
        if (l > bl && !strncasecmp(name + 3, kUltKindNames[k], l) && name[3 + l] == '_') best = k, bl = l;
    }
    if (best < 0) return;
    char p[160];
    snprintf(p, sizeof p, "sound/bank/%s/%s_%s_c00", vc ? "fighter_voice" : "fighter", vc ? "vc" : "se", kUltKindNames[best]);
    add_bank(b, p);
}

// --- the games ---------------------------------------------------------------------------------------------------

static void run_render(Job *j, AuMixer *m, const AuGame *g, s32 (*busy)(const void *), bool melee)
{
    for (u32 i = 0; i < j->n; i++) {
        const char *us = strchr(j->names[i], '_');
        if (!us || strncmp(j->names[i], melee ? "sfx_" : "fgm_", 4)) continue;
        SimEvent ev;
        memset(&ev, 0, sizeof ev);
        ev.entity = -1;
        u32 id = (u32)strtoul(us + 1, NULL, 10);
        if (melee) {
            ev.game = SM_GAME_MELEE;
            ev.kind = MELEE_EV_SFX;
            ev.nargs = MSFX_NARGS;
            ev.args[MSFX_ID] = id;
            ev.args[MSFX_VOL] = 127;
            ev.args[MSFX_PAN] = 64;
        } else {
            ev.game = SM_GAME_SSB64;
            ev.kind = SSB64_EV_SFX;
            ev.nargs = SSB64_SFX_NARGS;
            ev.args[SSB64_SFX_ID] = id;
            ev.args[SSB64_SFX_SLOT] = SSB64_SLOT_NONE;
            ev.args[SSB64_SFX_BALANCE] = SSB64_BALANCE_NONE;
        }
        u32 frames = 0;
        s16 *pcm = uisndx_render_event(m, g, &ev, busy, &frames);
        if (!pcm) continue;
        AuPcm p = { pcm, frames, AU_RATE, 2, 0, 0 };
        put(j, (s32)i, &p);
        free(pcm);
    }
}

// Render every name of the job through its game's adapter (a mixer of its own: callers on other threads too).
static void run_job(Job *jp)
{
    Job *const j = jp;
    const s32 game = j->game;
    AuMixer *mix = malloc(sizeof *mix);   // (large)
    if (!mix) return;
    uisndx_prepare_mixer(mix);
    AuSetup st;
    memset(&st, 0, sizeof st);
    st.stage = -1;
    for (s32 i = 0; i < AU_SETUP_FIGHTERS; i++) st.fighter_kinds[i] = -1;
    switch (game) {
    case MGAME_SSB64: {
        Ssb64Audio *a = ssb64_audio_create(mix, &st);
        if (a) {
            AuGame g = ssb64_audio_game(a);
            run_render(j, mix, &g, (s32(*)(const void *))ssb64_audio_players, false);
        }
        ssb64_audio_destroy(a);
        break;
    }
    case MGAME_MELEE: {
        MeleeAudioSetup ms;
        memset(&ms, 0, sizeof ms);
        for (s32 i = 0; i < 8; i++) ms.fighter_kinds[i] = -1;
        MeleeAudio *a = melee_audio_create(mix, &ms);
        if (a) {
            AuGame g = melee_audio_game(a);
            run_render(j, mix, &g, (s32(*)(const void *))melee_audio_active, true);
        }
        melee_audio_destroy(a);
        break;
    }
    case MGAME_BRAWL: {
        BrawlAudio *a = brawl_audio_create(mix, &st);
        for (u32 i = 0; a && i < j->n; i++)
            if (!j->done[i]) brawl_audio_export_prefix(a, j->names[i], "picks", export_cb, j);   // (a prefix: the exact name is the filter)
        brawl_audio_destroy(a);
        break;
    }
    case MGAME_SM4SH:
    case MGAME_ULTIMATE: {
        // each name's banks, then each bank exported once for every name still wanted (export_cb takes any of them)
        Banks *nb = calloc(j->n ? j->n : 1, sizeof *nb);
        if (!nb) break;
        for (u32 i = 0; i < j->n; i++) {
            if (j->banks[i] && j->banks[i][0]) add_bank(&nb[i], j->banks[i]);
            else if (game == MGAME_SM4SH) sm4sh_banks(j->names[i], &nb[i]);
            else ult_banks(j->names[i], &nb[i]);
        }
        for (u32 i = 0; i < j->n; i++)
            for (u32 k = 0; k < nb[i].n && !j->done[i]; k++) {   // (an adapter holds 24 banks: a fresh one a bank)
                if (game == MGAME_SM4SH) {
                    Sm4shAudio *a = sm4sh_audio_create(mix, &st);
                    if (a) sm4sh_audio_export_bank(a, nb[i].path[k], export_cb, j);
                    sm4sh_audio_destroy(a);
                } else {
                    UltAudio *a = ult_audio_create(mix, &st);
                    if (a) ult_audio_export_bank(a, nb[i].path[k], export_cb, j);
                    ult_audio_destroy(a);
                }
            }
        free(nb);
        break;
    }
    default: break;
    }
    free(mix);
}

u32 selpicksx_render(s32 game, const char *const *names, const char *const *banks, const char *const *paths, u32 n, f32 *peak, FILE *log)
{
    if (game < 0 || game >= MGAME_COUNT || !paths) return 0;
    Job *j = calloc(1, sizeof *j);
    if (!j) return 0;
    j->game = game;
    j->log = log;
    for (u32 i = 0; i < n && j->n < MAX_NAMES; i++) {
        j->names[j->n] = names[i], j->paths[j->n] = paths[i], j->banks[j->n] = banks ? banks[i] : NULL;
        j->n++;
    }
    run_job(j);
    for (u32 i = 0; peak && i < n; i++) peak[i] = i < j->n && j->done[i] ? j->peak[i] : 0.0F;
    u32 w = j->written;
    free(j);
    return w;
}

u32 selpicksx_extract(s32 game, const char *const *names, u32 n, FILE *log)
{
    if (game < 0 || game >= MGAME_COUNT) return 0;
    Job *j = calloc(1, sizeof *j);
    if (!j) return 0;
    j->game = game;
    j->log = log;
    for (u32 i = 0; i < n && j->n < MAX_NAMES; i++) j->names[j->n++] = names[i];
    run_job(j);
    // the ones that did not come out: remembered (a different build or a new picker run: delete failed.txt)
    char d[1100], p[1200];
    if (dir_of(game, d, sizeof d) && sm_cache_mkdirs(d)) {
        snprintf(p, sizeof p, "%s/failed.txt", d);
        FILE *f = NULL;
        for (u32 i = 0; i < j->n; i++) {
            if (j->done[i]) continue;
            if (!f) f = fopen(p, "a");
            if (f) fprintf(f, "%s\n", j->names[i]);
            if (log) fprintf(log, "selpicks: %s:%s can't be extracted: skipped\n", kManifestGameKeys[game], j->names[i]);
        }
        if (f) fclose(f);
    }
    u32 w = j->written;
    free(j);
    return w;
}
