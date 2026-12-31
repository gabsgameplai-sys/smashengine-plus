// sysaudio — extract each game's narrator and system sounds into the import cache, as WAV files (headless:
// nothing plays). Per game the user has (gamedata), under <cache>/<game>/sysaudio/:
//   narrator/<call>.wav   each call of the match start and end (sm_start.h SmCall: ready, 3, 2, 1, go, game, time,
//                         sudden_death, winner_is, no_contest) as the app plays it: an SM_EV_NARRATE event through
//                         the game's own audio adapter and the shared mixer (48 kHz stereo), so what this writes is
//                         what a match on that game's stage says, dry: the mixer's aux_bypass leaves out the
//                         effects Brawl runs live on its narrator (the app and uiplayer add them);
//   <group>/<name>.wav    the narrator's and the system's banks as the game's data has them (each sound decoded at
//                         its own rate and channels; the adapters' export functions name them):
//                           SSB64     fgm/ every FGM script rendered through the adapter (the announcer's calls
//                                     among them: ssb64_audio_call_fgm), 48 kHz
//                           Melee     nr_name, nr_vs, nr_1p, nr_title, nr_select (the narrator), main (the system
//                                     sounds): each .ssm's samples by their global id
//                           Brawl     narration (snd_se_narration_*, snd_se_Narration_*), system (snd_se_system_*),
//                                     common (snd_se_common_*), menu (snd_se_menu_*)
//                           Smash 4   snd_se_narration_common/_menu/_characall, snd_se_menu, snd_se_menu2, snd_se_Result, snd_se_joucyu
//                           Ultimate  vc_narration_common (and its append), vc_narration_characall, se_common
//                                     (the menus' banks under sound/bank/outgame and ingame: names not known yet)
//   names/<fighter>.wav   each of the game's fighters' name call (SM_CALL_NAME: "Fox!"), through the adapter as
//                         narrator/ is, named by the fighter's manifest id (data/fighters.toml; a kind the manifest
//                         doesn't list: <game>_<kind>); names/index.tsv lists every fighter of the game's roster with
//                         the clip it maps to (the game's own sound id or name; "-" none) and whether it rendered;
//   names/<fighter>_c<NN>.wav  costume NN's own call where it differs from the fighter's (Smash 4's and Ultimate's
//                         Koopalings, Alph, the female Villager...; Ultimate's Alex, Zombie, Enderman: costname.h);
//   index.tsv             every file written: group, name, frames, rate, channels, peak;
//   ui/<action>/<name>.wav the game's own menu sounds for the UI actions (uisndx.h's catalogue; FRONTEND §3.19), with
//                         ui/index.tsv (action, name, file, frames, rate, channels, peak, source, what, ref): what the
//                         menus' sound map (ui_sounds.toml) names as "<game>:<name>".
// The cache is normally outside the repo (sm_cache.h); files written here may be committed in the repo.
//
//   sysaudio [GAMEDATA_USAGE] [--cache-dir DIR] [--games LIST] [--calls-only | --ui-only] [--out DIR]
//   sysaudio [GAMEDATA_USAGE] [--cache-dir DIR] [--games LIST] --fighters DIR
//   sysaudio [GAMEDATA_USAGE] [--cache-dir DIR] [--games LIST] --picks [FILE]
//   sysaudio [GAMEDATA_USAGE] [--cache-dir DIR] [--games LIST] --victory [FIGHTER]
//   sysaudio [GAMEDATA_USAGE] [--cache-dir DIR] [--games LIST] --victory-fx [FIGHTER]
//   sysaudio [--cache-dir DIR] --loudness
//   sysaudio [--cache-dir DIR] --css-mix DIR GAME:FIGHTER[~COSTUME][/MOTION],...
//
// --ui-only writes the menu sounds (ui/) alone.
// --fighters DIR writes the fighters' sounds instead (tools/sounds/clippicker.py's input), under DIR/<game>/<group>/<name>.wav
//   with DIR/<game>/index.tsv (group, name, frames, rate, channels, peak, PCM hash). Melee: each fighter bank's and each
//   stage bank's sounds rendered through the adapter by sound id (groups "bank_<ssm>", "stage_<ssm>", name "sfx_<id>", as
//   ui_sounds.toml names them; the size-modified ids +1 / +2 of a sound, its pitch -350 / +450 cents, are written too). Brawl:
//   every "snd_vc_*" RSAR sound (group: the fighter token of its name), the "snd_se_<fighter>_*" ones (group "se_<token>"),
//   the stages' "snd_se_stage_<stage>_*" (group "stage_<stage>"). Smash 4: each fighter's snd_vc_* and snd_se_* nus3banks
//   (group: the bank's file name, the tones) and the stages' sound banks (group "stage_<Stage>"). Ultimate: each fighter's
//   fighter_voice/vc_<kind>_c<NN> and fighter/se_<kind>_c<NN> entries. --wanted FILE ("<game>\t<bank>\t<name>" lines, from
//   sndaudit --sounds) adds the sounds the fighters' moves play from the shared banks (group "shared"). SSB64's are the fgm/
//   renders of a plain run (the voices' FGM ids are gm/gmsound.h's). Clips over 6 s and near silent ones are left out.
// --picks [FILE] extracts the clips data/css/select_sounds.toml (or FILE) picks into <cache>/<game>/sysaudio/picks/ (selpicksx.h),
//   what the app does itself when the cache lacks them.
// --victory [FIGHTER] extracts the fighters' victory and taunt motions' own sounds (victoryx.h) into
//   <cache>/<game>/sysaudio/victory/ (the clips and index.tsv), every fighter of each game or one (a manifest id): what the
//   app does itself when the cache lacks them; prints the index's events per fighter and motion.
// --loudness prints the character select's balance (vicnorm.h): each game's victory sets measured (the cache's table, built
//   and stored when missing) and its narrator's name calls, as a TSV (kind, game, fighter, motion, LUFS, peak, gain). Reads
//   the cache only.
// --css-mix DIR GAME:FIGHTER,... renders each fighter's lock-in through the menus' player offline (the call and its select
//   motion's sounds) with the balance off, its levels alone and all of it, into DIR as WAVs, and prints each stem's loudness.
// --victory-fx [FIGHTER] extracts the same motions' effects and objects (vicfxindex.h) into <cache>/<game>/victory_fx/index.tsv
//   (the games with a collector) and prints them per fighter and motion (SM_VICFX_DUMP=1: every cosmetic command walked).
// --out DIR writes under DIR/<game>/sysaudio instead of the cache. Exit 1 if a game opened but none of its calls
// rendered, else 0.
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "au_game.h"
#include "au_mix.h"
#include "au_wav.h"
#include "costname.h"
#include "brawl_audio.h"
#include "fsession.h"
#include "gamedata.h"
#include "manifest.h"
#include "melee_audio.h"
#include "melee_sound.h"
#include "melee_fighters.h"
#include "sm4sh_audio.h"
#include "sm_lock.h"
#include "sm4sh_fs.h"
#include "sm4sh_game.h"
#include "sm_cache.h"
#include "sm_path.h"
#include "sm4sh_fighters.h"
#include "brawl_fighters.h"
#include "ult_fighters.h"
#include "gen/ssb64_tables.h"
#include "ssb64_audio.h"
#include "ssb64_sound.h"
#include "ult_audio.h"
#include "selpicks.h"
#include "selpicksx.h"
#include "victory.h"
#include "vicfxindex.h"
#include "vicnorm.h"
#include "au_lufs.h"
#include "uiplayer.h"
#include "uisnd.h"
#include "victoryx.h"
#include "uisndx.h"

typedef struct Out {
    char dir[1024];     // <root>/<game>/sysaudio
    FILE *index;
    u32 files;
    u64 bytes;
} Out;

static void sanitize(const char *in, char *out, size_t n)
{
    size_t k = 0;
    for (; *in && k + 1 < n; in++) {
        char c = *in;
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
        out[k++] = ok ? c : '_';
    }
    out[k] = 0;
}

static f32 peak_s16(const s16 *p, size_t n)
{
    s32 m = 0;
    for (size_t i = 0; i < n; i++) {
        s32 v = p[i] < 0 ? -(s32)p[i] : p[i];
        if (v > m) m = v;
    }
    return (f32)m / 32768.0F;
}

static void write_clip(Out *o, const char *group, const char *name, const AuPcm *pcm)
{
    char g[128], nm[160], dir[1200], path[1400];
    sanitize(group, g, sizeof g);
    sanitize(name, nm, sizeof nm);
    snprintf(dir, sizeof dir, "%s/%s", o->dir, g);
    sm_cache_mkdirs(dir);
    snprintf(path, sizeof path, "%s/%s.wav", dir, nm);
    if (!au_wav_write_s16(path, pcm->data, pcm->frames, pcm->channels, pcm->rate)) {
        fprintf(stderr, "sysaudio: can't write %s\n", path);
        return;
    }
    f32 pk = peak_s16(pcm->data, (size_t)pcm->frames * pcm->channels);
    fprintf(o->index, "%s\t%s\t%u\t%u\t%u\t%.3f\n", g, nm, (unsigned)pcm->frames, (unsigned)pcm->rate, (unsigned)pcm->channels, (double)pk);
    o->files++;
    o->bytes += (u64)pcm->frames * pcm->channels * 2u;
}

static void export_fn(void *user, const char *group, const char *name, const AuPcm *pcm) { write_clip(user, group, name, pcm); }

// --- rendering an event through a game's adapter (what the app does with it) --------------------------------

#define RENDER_MAX (AU_RATE * 6)
#define CHUNK 512

static bool voices_active(const AuMixer *m)
{
    for (u32 i = 0; i < AU_MAX_VOICES; i++)
        if (m->v[i].active) return true;
    return false;
}

// The event's sound, rendered until it and its voices are done (8 s at most), the trailing silence cut. *frames 0:
// silent (the adapter has no such sound). The PCM is heap.
// The adapter's own sound engine still running something (a script between notes), for render_event.
static s32 (*s_busy)(const void *self);

static s16 *render_event(AuMixer *m, const AuGame *g, const SimEvent *ev, u32 *frames)
{
    *frames = 0;
    if (!g->want || !g->want(g->self, ev)) return NULL;
    static u64 tick = 1000;
    FxInst fi;
    memset(&fi, 0, sizeof fi);
    fi.alive = 1;
    fi.tick = tick += 1000;   // (each its own key: the adapters remember causes)
    fi.ev = *ev;
    g->spawn((void *)g->self, &fi);
    if (g->final) g->final(g->self, &fi);
    f32 *buf = malloc(sizeof(f32) * 2 * RENDER_MAX);
    u32 n = 0, last_loud = 0, quiet_since = 0;
    while (n < RENDER_MAX) {
        au_mix_render(m, buf + 2 * n, CHUNK);
        for (u32 i = 0; i < CHUNK; i++)
            if (fabsf(buf[2 * (n + i)]) > 1e-4F || fabsf(buf[2 * (n + i) + 1]) > 1e-4F) last_loud = n + i + 1;
        n += CHUNK;
        if (!voices_active(m) && !(s_busy && s_busy(g->self) > 0)) {
            if (!quiet_since) quiet_since = n;
            if (n - quiet_since >= AU_RATE / 4) break;   // (a script may start its next sample a little later)
        } else {
            quiet_since = 0;
        }
    }
    // whatever still runs (a looping sound) stops, as a cancel does, and flushes
    if (g->cancel) g->cancel(g->self, &fi);
    f32 flush[2 * 4096];
    au_mix_render(m, flush, 4096);
    au_voice_kill_all(m);
    s16 *pcm = NULL;
    if (last_loud) {
        u32 keep = last_loud + AU_RATE / 50 < n ? last_loud + AU_RATE / 50 : n;
        pcm = malloc(sizeof(s16) * 2 * keep);
        for (u32 i = 0; i < 2 * keep; i++) {
            f32 v = buf[i] * 32767.0F;
            pcm[i] = (s16)(v > 32767.0F ? 32767.0F : v < -32768.0F ? -32768.0F : v);
        }
        *frames = keep;
    }
    free(buf);
    return pcm;
}

static void prepare_mixer(AuMixer *m)
{
    au_mix_init(m);
    m->master = 1.0F;
    for (u32 b = 0; b < AU_BUS_COUNT; b++) m->bus_vol[b] = 1.0F;
    m->music_mute = true;
    m->aux_bypass = true;   // the clips as the data has them: dry (the games' reverbs run live: the app and uiplayer add them)
    // the start-up fade (au_mix_init: AU_SAFE_FADE_IN) out of the way before the first sound
    f32 tmp[2 * 2048];
    au_mix_render(m, tmp, 2048);
}

// Each call through the adapter: narrator/<call>.wav. Returns the calls that made a sound.
static u32 render_calls(Out *o, AuMixer *m, const AuGame *g, GameId game)
{
    u32 n = 0;
    for (u32 c = 0; c < SM_CALL_COUNT; c++) {
        if (c == SM_CALL_NAME) continue;   // (render_names)
        SimEvent ev;
        memset(&ev, 0, sizeof ev);
        ev.entity = -1;
        ev.game = game;
        ev.kind = SM_EV_NARRATE;
        ev.nargs = 1;
        ev.args[0] = c;
        u32 frames;
        s16 *pcm = render_event(m, g, &ev, &frames);
        if (!pcm) continue;
        AuPcm p = { pcm, frames, AU_RATE, 2, 0, 0 };
        write_clip(o, "narrator", kSmCallNames[c], &p);
        free(pcm);
        n++;
    }
    return n;
}

// --- the fighters' name calls ---------------------------------------------------------------------------

static Manifest s_manifest;
static SessionContent s_content;
static bool s_have_content;

// The game's own name for a fighter kind, and the clip the adapter maps it to ("-" none), for names/index.tsv.
static void name_source(ManifestGame g, s32 kind, char *kname, size_t nk, char *src, size_t ns)
{
    snprintf(kname, nk, "%d", (int)kind);
    snprintf(src, ns, "-");
    switch (g) {
    case MGAME_SSB64: {
        if (kind >= 0 && kind < (s32)SM_ARRAY_COUNT(kSSB64Chars)) snprintf(kname, nk, "%s", kSSB64Chars[kind].name);
        s32 f = ssb64_audio_name_fgm(kind);
        if (f >= 0) snprintf(src, ns, "fgm %d", (int)f);
        break;
    }
    case MGAME_MELEE: {
        if (kind >= 0 && kind < (s32)SM_ARRAY_COUNT(kMeleeFighters)) snprintf(kname, nk, "%s", kMeleeFighters[kind].name);
        s32 id = melee_audio_name_id(kind);
        if (id >= 0) snprintf(src, ns, "0x%X", (unsigned)id);
        break;
    }
    case MGAME_BRAWL: {
        for (s32 i = 0; i < BRAWL_NFIGHTERS; i++)
            if (kBrawlFighters[i].kind == kind) snprintf(kname, nk, "%s", kBrawlFighters[i].name);
        const char *n = brawl_audio_name_sound(kind);
        if (n) snprintf(src, ns, "%s", n);
        break;
    }
    case MGAME_SM4SH: {
        const char *k = sm4sh_kind_name(kind), *bank, *tone;
        if (k) snprintf(kname, nk, "%s", k);
        if (sm4sh_audio_name_tone(kind, &bank, &tone)) snprintf(src, ns, "%s", tone);
        break;
    }
    case MGAME_ULTIMATE: {
        const char *k = ult_kind_name(kind), *bank, *label;
        if (k) snprintf(kname, nk, "%s", k);
        if (ult_audio_name_label(kind, &bank, &label)) snprintf(src, ns, "%s", label);
        break;
    }
    default: break;
    }
}

// Every fighter of the game's roster: names/<id>.wav through the adapter, names/index.tsv. Returns the calls rendered.
static u32 render_names(Out *o, AuMixer *m, const AuGame *g, ManifestGame mg, u32 *nfighters)
{
    *nfighters = 0;
    if (!s_have_content) return 0;
    char dir[1200], path[1300];
    snprintf(dir, sizeof dir, "%s/names", o->dir);
    sm_cache_mkdirs(dir);
    snprintf(path, sizeof path, "%s/index.tsv", dir);
    FILE *idx = fopen(path, "w");
    if (!idx) return 0;
    fprintf(idx, "fighter\tname\tkind\tclip\tframes\tpeak\n");
    u32 n = 0;
    for (s32 r = 0; r < s_content.nroster; r++) {
        const SessionFighter *sf = &s_content.roster[r];
        if (sf->game != (s32)mg) continue;
        (*nfighters)++;
        char kname[MANIFEST_KIND_MAX + 8], src[96], id[MANIFEST_ID_MAX + 16];
        name_source(mg, sf->kind, kname, sizeof kname, src, sizeof src);
        const ManifestFighter *mf = sf->fighter >= 0 ? &s_manifest.f[sf->fighter] : NULL;
        if (mf) snprintf(id, sizeof id, "%s", mf->id);
        else snprintf(id, sizeof id, "%s_%s", kManifestGameKeys[mg], kname);
        SimEvent ev;
        memset(&ev, 0, sizeof ev);
        ev.entity = -1;
        ev.game = (GameId)(mg + 1);
        ev.kind = SM_EV_NARRATE;
        ev.nargs = 3;
        ev.args[0] = SM_CALL_NAME;
        ev.args[1] = (u32)(mg + 1);
        ev.args[2] = (u32)sf->kind;
        u32 frames = 0;
        s16 *pcm = render_event(m, g, &ev, &frames);
        f32 pk = 0.0F;
        if (pcm) {
            AuPcm p = { pcm, frames, AU_RATE, 2, 0, 0 };
            write_clip(o, "names", id, &p);
            pk = peak_s16(pcm, (size_t)frames * 2u);
            n++;
        }
        fprintf(idx, "%s\t%s\t%s\t%s\t%u\t%.3f\n", id, mf ? mf->name : sf->label, kname, src, (unsigned)frames, (double)pk);
        // each costume with a call of its own (costname.h: SM_EV_NARRATE's args[3]): names/<id>_c<NN>.wav, where it
        // differs from the fighter's
        for (s32 k = 0; pcm && k < sf->ncostumes; k++) {
            const s32 slot = session_costume(&s_content, r, k).slot;
            ev.nargs = 4;
            ev.args[3] = (u32)slot + 1u;
            u32 cf = 0;
            s16 *cp = render_event(m, g, &ev, &cf);
            if (cp && (cf != frames || memcmp(cp, pcm, (size_t)frames * 2u * sizeof *pcm))) {
                char cid[MANIFEST_ID_MAX + 24], suf[8];
                costname_call_suffix(slot, suf, sizeof suf);
                snprintf(cid, sizeof cid, "%s%s", id, suf);
                AuPcm p = { cp, cf, AU_RATE, 2, 0, 0 };
                write_clip(o, "names", cid, &p);
                const char *own = costname_label(mg, sf->kind, slot);
                fprintf(idx, "%s\t%s\t%s\t%s costume %d\t%u\t%.3f\n", cid, own ? own : sf->label, kname, src, (int)slot, (unsigned)cf,
                        (double)peak_s16(cp, (size_t)cf * 2u));
                n++;
            }
            free(cp);
        }
        free(pcm);
    }
    fclose(idx);
    return n;
}

// SSB64: every FGM script through the adapter (fgm/fgm_<id>)
static void ssb64_fgms(Out *o, AuMixer *m, const AuGame *g, Ssb64Audio *a)
{
    u32 ns = ssb64_audio_info(a).nscripts;
    for (u32 id = 0; id < ns; id++) {
        SimEvent ev;
        memset(&ev, 0, sizeof ev);
        ev.entity = -1;
        ev.game = SM_GAME_SSB64;
        ev.kind = SSB64_EV_SFX;
        ev.nargs = SSB64_SFX_NARGS;
        ev.args[SSB64_SFX_ID] = id;
        ev.args[SSB64_SFX_SLOT] = SSB64_SLOT_NONE;
        ev.args[SSB64_SFX_BALANCE] = SSB64_BALANCE_NONE;
        u32 frames;
        s16 *pcm = render_event(m, g, &ev, &frames);
        if (!pcm) continue;
        char name[32];
        snprintf(name, sizeof name, "fgm_%03u", (unsigned)id);
        AuPcm p = { pcm, frames, AU_RATE, 2, 0, 0 };
        write_clip(o, "fgm", name, &p);
        free(pcm);
    }
}

static bool open_out(Out *o, const char *root, const char *game)
{
    memset(o, 0, sizeof *o);
    if (root) snprintf(o->dir, sizeof o->dir, "%s/%s/sysaudio", root, game);
    else {
        char rel[64];
        snprintf(rel, sizeof rel, "%s/sysaudio", game);
        if (!sm_cache_path(o->dir, sizeof o->dir, rel)) return false;
    }
    if (!sm_cache_mkdirs(o->dir)) return false;
    char p[1100];
    snprintf(p, sizeof p, "%s/index.tsv", o->dir);
    o->index = fopen(p, "w");
    if (!o->index) return false;
    fprintf(o->index, "group\tname\tframes\trate\tchannels\tpeak\n");
    return true;
}

static u32 s_names, s_nfighters;   // the game's name calls rendered, its roster (render_names)

static void close_out(Out *o, const char *label, u32 calls)
{
    if (o->index) fclose(o->index);
    printf("%-9s %3u narrator calls, %3u/%3u fighters named, %5u files, %7.1f MB  -> %s\n", label, (unsigned)calls,
           (unsigned)s_names, (unsigned)s_nfighters, (unsigned)o->files, (double)o->bytes / (1024.0 * 1024.0), o->dir);
    s_names = s_nfighters = 0;
}


// --- the fighters' voices (--fighters) ----------------------------------------------------------------------

typedef struct FOut {
    char root[1024];    // <dir>/<game>
    FILE *index;
    u32 files, skipped;
    u64 seen[1024];     // (name, PCM) of what the current fighter's earlier banks wrote: its costumes' banks repeat most of them
    u32 nseen;
    char group[96];     // current group (a callback overrides it where the group is in the name)
    bool group_from_name;
    bool only_wanted;   // write only the sounds --wanted names
    char game[12];
    char bank[160];     // the bank being exported (Smash 4's and Ultimate's: its path), "" none
} FOut;

// --wanted FILE: "<game>\t<bank>\t<name>" lines (clippicker.py: the shared sounds the fighters' moves play, from sndaudit --sounds)
typedef struct Wanted { char game[12], bank[128], name[128]; } Wanted;
static Wanted *s_wanted;
static u32 s_nwanted;

static void wanted_load(const char *path)
{
    FILE *f = fopen(path, "r");
    char line[512];
    u32 cap = 0;
    while (f && fgets(line, sizeof line, f)) {
        char *a = strtok(line, "\t\n"), *b = strtok(NULL, "\t\n"), *c = strtok(NULL, "\t\n");
        if (!a || !b || !c) continue;
        if (s_nwanted == cap) s_wanted = realloc(s_wanted, sizeof *s_wanted * (cap = cap ? cap * 2 : 1024));
        Wanted *w = &s_wanted[s_nwanted++];
        snprintf(w->game, sizeof w->game, "%s", a);
        snprintf(w->bank, sizeof w->bank, "%s", strcmp(b, "-") ? b : "");
        snprintf(w->name, sizeof w->name, "%s", c);
    }
    if (f) fclose(f);
}

static bool wanted_has(const char *game, const char *name)
{
    for (u32 i = 0; i < s_nwanted; i++)
        if (!strcmp(s_wanted[i].game, game) && !strcasecmp(s_wanted[i].name, name)) return true;
    return false;
}

static u64 pcm_hash(const AuPcm *p)
{
    u64 h = 1469598103934665603ull;
    size_t n = (size_t)p->frames * p->channels;
    for (size_t i = 0; i < n; i++) h = (h ^ (u16)p->data[i]) * 1099511628211ull;
    return h ^ p->frames;
}

static void fighter_clip(void *user, const char *group, const char *name, const AuPcm *pcm)
{
    FOut *o = user;
    char gname[96];
    if (o->group_from_name) {   // Brawl: snd_vc_<token>_...
        const char *a = name + (strncasecmp(name, "snd_vc_", 7) ? 0 : 7);
        size_t k = 0;
        while (a[k] && a[k] != '_' && k + 1 < sizeof gname) { gname[k] = a[k] >= 'A' && a[k] <= 'Z' ? (char)(a[k] + 32) : a[k]; k++; }
        gname[k] = 0;
        group = gname;
    } else if (o->group[0]) {
        group = o->group;
    }
    if (o->only_wanted && !wanted_has(o->game, name)) return;
    if (!pcm->frames || pcm->frames > (u32)pcm->rate * 6u) { o->skipped++; return; }
    f32 pk = peak_s16(pcm->data, (size_t)pcm->frames * pcm->channels);
    if (pk < 0.004F) { o->skipped++; return; }
    char g[128], nm[160], dir[1200], path[1400];
    sanitize(group, g, sizeof g);
    sanitize(name, nm, sizeof nm);
    u64 h = pcm_hash(pcm);
    u64 key = h;
    for (const char *c = nm; *c; c++) key = (key ^ (u8)*c) * 1099511628211ull;
    for (u32 i = 0; i < o->nseen; i++)
        if (o->seen[i] == key) { o->skipped++; return; }
    if (o->nseen < SM_ARRAY_COUNT(o->seen)) o->seen[o->nseen++] = key;
    snprintf(dir, sizeof dir, "%s/%s", o->root, g);
    sm_cache_mkdirs(dir);
    snprintf(path, sizeof path, "%s/%s.wav", dir, nm);
    if (!au_wav_write_s16(path, pcm->data, pcm->frames, pcm->channels, pcm->rate)) return;
    fprintf(o->index, "%s\t%s\t%u\t%u\t%u\t%.3f\t%016llx\t%s\n", g, nm, (unsigned)pcm->frames, (unsigned)pcm->rate, (unsigned)pcm->channels,
            (double)pk, (unsigned long long)h, o->bank[0] ? o->bank : "-");
    o->files++;
}

static bool fout_open(FOut *o, const char *dir, const char *game)
{
    memset(o, 0, sizeof *o);
    snprintf(o->game, sizeof o->game, "%s", game);
    snprintf(o->root, sizeof o->root, "%s/%s", dir, game);
    if (!sm_cache_mkdirs(o->root)) return false;
    char p[1100];
    snprintf(p, sizeof p, "%s/index.tsv", o->root);
    o->index = fopen(p, "w");
    if (!o->index) return false;
    fprintf(o->index, "group\tname\tframes\trate\tchannels\tpeak\thash\tbank\n");
    return true;
}

static void fout_close(FOut *o, const char *label)
{
    if (o->index) fclose(o->index);
    printf("%-9s %5u fighter clips (%u left out)  -> %s\n", label, (unsigned)o->files, (unsigned)o->skipped, o->root);
}

// Melee: the fighter banks (lbaudio_ax.c ssm_files order: bank = sound id / 10000) and the stage banks
static bool melee_render_id(FOut *o, AuMixer *m, const AuGame *g, s32 id)
{
    SimEvent ev;
    memset(&ev, 0, sizeof ev);
    ev.entity = -1;
    ev.game = SM_GAME_MELEE;
    ev.kind = MELEE_EV_SFX;
    ev.nargs = MSFX_NARGS;
    ev.args[MSFX_ID] = (u32)id;
    ev.args[MSFX_VOL] = 127;
    ev.args[MSFX_PAN] = 64;
    u32 frames;
    s16 *pcm = render_event(m, g, &ev, &frames);
    if (!pcm) return false;
    char name[32];
    snprintf(name, sizeof name, "sfx_%d", (int)id);
    AuPcm p = { pcm, frames, AU_RATE, 2, 0, 0 };
    fighter_clip(o, o->group, name, &p);
    free(pcm);
    return true;
}

static void fighters_melee(const char *dir, AuMixer *m)
{
    // (every size-modified sound is three ids: the normal one, +1 for the Super Mushroom and +2 for the Poison
    // Mushroom, the same script with its pitch -350 / +450 cents: ft_80087C70, "Player_AdjustSFXIDForSizeModifier".
    // They are written all the same, as sfx_<id>; the picker leaves the two out.)
    static const struct { const char *ssm; s32 bank; } kBanks[] = {
        { "captain", 6 }, { "clink", 7 }, { "dk", 8 }, { "drmario", 9 }, { "falco", 10 }, { "fox", 11 }, { "gkoopa", 12 },
        { "ice", 13 }, { "kirby", 14 }, { "koopa", 15 }, { "link", 16 }, { "luigi", 17 }, { "mario", 18 }, { "mars", 19 },
        { "mewtwo", 20 }, { "ness", 21 }, { "peach", 22 }, { "pichu", 23 }, { "pikachu", 24 }, { "purin", 25 }, { "samus", 26 },
        { "zs", 27 }, { "yoshi", 28 }, { "gw", 29 }, { "ganon", 30 }, { "emblem", 31 }, { "mhands", 32 },
        // the stages' (the group is "stage_<ssm>")
        { "castle", 34 }, { "corneria", 35 }, { "greatbay", 36 }, { "kongo", 37 }, { "mutecity", 38 }, { "onett", 39 },
        { "zebes", 40 }, { "garden", 41 }, { "klaid", 42 }, { "greens", 43 }, { "venom", 44 }, { "bigblue", 45 },
        { "fourside", 46 }, { "pupupu", 47 }, { "pstadium", 48 },
    };
    prepare_mixer(m);
    MeleeAudioSetup ms;
    memset(&ms, 0, sizeof ms);
    ms.stage = "battle";
    for (s32 i = 0; i < 8; i++) ms.fighter_kinds[i] = -1;
    MeleeAudio *a = melee_audio_create(m, &ms);
    s_busy = (s32(*)(const void *))melee_audio_active;
    FOut o;
    if (a && fout_open(&o, dir, "melee")) {
        AuGame g = melee_audio_game(a);
        for (u32 b = 0; b < SM_ARRAY_COUNT(kBanks); b++) {
            snprintf(o.group, sizeof o.group, "%s%s", kBanks[b].bank >= 34 ? "stage_" : "bank_", kBanks[b].ssm);
            u32 miss = 0;
            for (u32 i = 0; i < 1200 && miss < 120; i++) {
                s32 id = kBanks[b].bank * 10000 + (s32)i;
                if (!melee_audio_has_sound(a, id)) { miss++; continue; }
                miss = 0;
                melee_render_id(&o, m, &g, id);
            }
        }
        // the shared sounds the fighters' moves play (main.ssm and the rest): group "shared"
        snprintf(o.group, sizeof o.group, "shared");
        for (u32 i = 0; i < s_nwanted; i++) {
            if (strcmp(s_wanted[i].game, "melee")) continue;
            s32 id = atoi(s_wanted[i].name + (strncmp(s_wanted[i].name, "sfx_", 4) ? 0 : 4));
            if (melee_audio_has_sound(a, id)) melee_render_id(&o, m, &g, id);
        }
        fout_close(&o, "Melee");
    }
    melee_audio_destroy(a);
    s_busy = NULL;
}

// Brawl: snd_vc_* (the fighter's voices, snd_vc_select_*, snd_vc_ouen_*), then snd_se_<fighter>_* and the stages'
// snd_se_stage_<stage>_*, then the shared sounds the fighters' moves play
static const char *s_exact;   // the one name brawl_exact_clip passes

static void brawl_exact_clip(void *user, const char *group, const char *name, const AuPcm *pcm)
{
    FOut *o = user;
    if (!s_exact || strcasecmp(name, s_exact)) return;
    snprintf(o->group, sizeof o->group, "shared");
    fighter_clip(o, group, name, pcm);
}

static void brawl_se_clip(void *user, const char *group, const char *name, const AuPcm *pcm)
{
    static const char *const kSkip[] = { "advstage", "boss", "enemy", "common", "assist", "item", "narration", "menu", "system", "coinshooter",
                                         "zakoyellow", "zakored", "zakogreen", "zakoblue", "watch", "audience", "cleagetter", "target",
                                         "dispay", "homerun", "chararoll", "dragoon", "select", "timer", "thunder", "simple", "pokemon" };
    FOut *o = user;
    const char *t = name + 7;   // snd_se_
    char tok[48], tok2[48];
    size_t k = 0;
    while (t[k] && t[k] != '_' && k + 1 < sizeof tok) { tok[k] = (char)(t[k] >= 'A' && t[k] <= 'Z' ? t[k] + 32 : t[k]); k++; }
    tok[k] = 0;
    if (!strcmp(tok, "stage")) {
        const char *u = t[k] ? t + k + 1 : "";
        size_t j = 0;
        while (u[j] && u[j] != '_' && j + 1 < sizeof tok2) { tok2[j] = (char)(u[j] >= 'A' && u[j] <= 'Z' ? u[j] + 32 : u[j]); j++; }
        tok2[j] = 0;
        snprintf(o->group, sizeof o->group, "stage_%s", tok2);
    } else {
        for (u32 i = 0; i < SM_ARRAY_COUNT(kSkip); i++)
            if (!strcmp(tok, kSkip[i])) return;
        snprintf(o->group, sizeof o->group, "se_%s", tok);
    }
    fighter_clip(o, group, name, pcm);
}

static void fighters_brawl(const char *dir, AuMixer *m, const AuSetup *st)
{
    prepare_mixer(m);
    BrawlAudio *a = brawl_audio_create(m, st);
    FOut o;
    if (a && fout_open(&o, dir, "brawl")) {
        o.group_from_name = true;
        brawl_audio_export_prefix(a, "snd_vc_", "vc", fighter_clip, &o);
        o.group_from_name = false;
        brawl_audio_export_prefix(a, "snd_se_", "se", brawl_se_clip, &o);
        for (u32 i = 0; i < s_nwanted; i++) {
            if (strcmp(s_wanted[i].game, "brawl")) continue;
            s_exact = s_wanted[i].name;
            brawl_audio_export_prefix(a, s_exact, "shared", brawl_exact_clip, &o);
        }
        s_exact = NULL;
        fout_close(&o, "Brawl");
    }
    brawl_audio_destroy(a);
}

typedef struct VcWalk {
    char path[64][128];
    u32 n;
    bool stage;
} VcWalk;

static void vc_walk(const char *path, u32 size, u32 flags, void *user)
{
    (void)size, (void)flags;
    VcWalk *w = user;
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    size_t n = strlen(base);
    if (n <= 10 || strcmp(base + n - 9, ".nus3bank") || w->n >= 64) return;
    if (w->stage ? !strncmp(base, "sound", 5) : (!strncmp(base, "snd_vc_", 7) || !strncmp(base, "snd_se_", 7))) snprintf(w->path[w->n++], 128, "%s", path);
}

// Smash 4: each fighter's snd_vc_* and snd_se_* banks, the stages' sound banks, the shared banks the fighters' moves use
static void sm4sh_export_banks(FOut *o, AuMixer *m, const AuSetup *st, const char (*path)[128], u32 n, const char *group_override)
{
    Sm4shAudio *a = NULL;
    for (u32 i = 0; i < n; i++) {
        if (!a || i % 6 == 0) {   // (an adapter holds 24 banks)
            sm4sh_audio_destroy(a);
            a = sm4sh_audio_create(m, st);
        }
        if (!a) return;
        const char *base = strrchr(path[i], '/') + 1;
        snprintf(o->bank, sizeof o->bank, "%s", path[i]);
        snprintf(o->group, sizeof o->group, "%s", base);
        char *dot = strstr(o->group, ".nus3bank");
        if (dot) *dot = 0;
        if (group_override) {   // a stage: stage_<name>[_add], from stage/<set>/<Name>/sound/<file>
            char nm[64] = "";
            const char *q = strstr(path[i], "stage/");
            if (q && (q = strchr(q + 6, '/'))) {
                q++;
                const char *e = strchr(q, '/');
                snprintf(nm, sizeof nm, "%.*s", e ? (int)(e - q) : 40, q);
            }
            snprintf(o->group, sizeof o->group, "stage_%s%s", nm, strstr(path[i], "_add") ? "_add" : "");
        }
        sm4sh_audio_export_bank(a, path[i], fighter_clip, o);
    }
    o->bank[0] = 0;
    sm4sh_audio_destroy(a);
}

static void fighters_sm4sh(const char *dir, AuMixer *m, const AuSetup *st)
{
    prepare_mixer(m);
    Sm4shFs *fs = sm4sh_loader_fs();
    FOut o;
    if (fs && fout_open(&o, dir, "sm4sh")) {
        AuSetup none = *st;
        none.nfighters = 0;
        for (s32 k = 0; k < SM4SH_NKINDS_V117; k++) {
            VcWalk w = { { { 0 } }, 0, false };
            char prefix[96];
            snprintf(prefix, sizeof prefix, "fighter/%s/sound/", kSm4shKindNamesV117[k]);
            sm_lock(SM_GAME_SM4SH);
            sm4sh_fs_walk_prefix(fs, prefix, vc_walk, &w);
            sm_unlock(SM_GAME_SM4SH);
            o.nseen = 0;
            sm4sh_export_banks(&o, m, &none, (const char (*)[128])w.path, w.n, NULL);
        }
        {   // the stages' banks
            static VcWalk sw;
            memset(&sw, 0, sizeof sw);
            sw.stage = true;
            sm_lock(SM_GAME_SM4SH);
            sm4sh_fs_walk_prefix(fs, "stage/", vc_walk, &sw);
            sm_unlock(SM_GAME_SM4SH);
            o.nseen = 0;
            sm4sh_export_banks(&o, m, &none, (const char (*)[128])sw.path, sw.n, "stage");
        }
        {   // the shared banks the moves play from, only the sounds they play
            static char banks[64][128];
            u32 nb = 0;
            for (u32 i = 0; i < s_nwanted && nb < 64; i++) {
                if (strcmp(s_wanted[i].game, "sm4sh") || !s_wanted[i].bank[0] || !strncmp(s_wanted[i].bank, "fighter/", 8)) continue;
                bool seen = false;
                for (u32 j = 0; j < nb; j++) seen |= !strcmp(banks[j], s_wanted[i].bank);
                if (!seen) snprintf(banks[nb++], 128, "%s", s_wanted[i].bank);
            }
            o.only_wanted = true;
            o.nseen = 0;
            for (u32 i = 0; i < nb; i++) {
                sm4sh_export_banks(&o, m, &none, (const char (*)[128])banks[i], 1, NULL);
            }
            o.only_wanted = false;
        }
        fout_close(&o, "Smash 4");
    }
}

static void fighters_ult(const char *dir, AuMixer *m, const AuSetup *st)
{
    prepare_mixer(m);
    FOut o;
    if (fout_open(&o, dir, "ultimate")) {
        for (s32 k = 0; k < ULT_NKINDS; k++) {
            for (s32 pass = 0; pass < 2; pass++) {   // voices, then the fighter's sound effects (a bank each: 24 to an adapter)
                AuSetup one = *st;
                one.nfighters = 1;
                one.fighter_kinds[0] = k;
                UltAudio *a = ult_audio_create(m, &one);
                if (!a) continue;
                o.nseen = 0;
                for (s32 c = 0; c < 8; c++) {
                    char path[160];
                    snprintf(path, sizeof path, "sound/bank/%s/%s_%s_c%02d", pass ? "fighter" : "fighter_voice", pass ? "se" : "vc", kUltKindNames[k], (int)c);
                    snprintf(o.group, sizeof o.group, "%s_%s_c%02d", pass ? "se" : "vc", kUltKindNames[k], (int)c);
                    snprintf(o.bank, sizeof o.bank, "%s", path);
                    if (!ult_audio_export_bank(a, path, fighter_clip, &o) && c > 0) break;
                }
                ult_audio_destroy(a);
            }
        }
        {   // the shared banks the moves play from, only the sounds they play
            static char banks[64][128];
            u32 nb = 0;
            for (u32 i = 0; i < s_nwanted && nb < 64; i++) {
                if (strcmp(s_wanted[i].game, "ultimate") || !s_wanted[i].bank[0] || !strncmp(s_wanted[i].bank, "sound/bank/fighter", 18)) continue;
                bool seen = false;
                for (u32 j = 0; j < nb; j++) seen |= !strcmp(banks[j], s_wanted[i].bank);
                if (!seen) snprintf(banks[nb++], 128, "%s", s_wanted[i].bank);
            }
            o.only_wanted = true;
            for (u32 i = 0; i < nb; i++) {
                AuSetup none = *st;
                none.nfighters = 0;
                UltAudio *a = ult_audio_create(m, &none);
                snprintf(o.group, sizeof o.group, "shared");
                snprintf(o.bank, sizeof o.bank, "%s", banks[i]);
                o.nseen = 0;
                ult_audio_export_bank(a, banks[i], fighter_clip, &o);
                ult_audio_destroy(a);
            }
            o.only_wanted = false;
            o.bank[0] = 0;
        }
        fout_close(&o, "Ultimate");
    }
}

// --picks [FILE]: the clips data/css/select_sounds.toml (or FILE) picks, extracted into the cache (what the app does itself
// at start when the cache lacks them: selpicksx.h)
static int picks_mode(const char *file, u32 have)
{
    char path[1200], err[200];
    if (!file) snprintf(path, sizeof path, "%s/css/select_sounds.toml", sm_data_dir());
    else snprintf(path, sizeof path, "%s", file);
    SelPicks t;
    selpicks_init(&t);
    int r = selpicks_load(&t, path, err, sizeof err);
    if (r <= 0) {
        fprintf(stderr, "sysaudio: %s: %s\n", path, r < 0 ? err : "no such file");
        return r < 0 ? 1 : 0;
    }
    if (err[0]) fprintf(stderr, "sysaudio: %s: %s (that entry skipped)\n", path, err);
    for (s32 g = 0; g < MGAME_COUNT; g++) {
        static char names[512][SELP_ID_MAX];
        const char *list[512];
        u32 n = 0;
        for (s32 i = 0; i < t.n; i++)
            for (s32 k = 0; k < t.set[i].n; k++) {
                const char *id = t.set[i].pick[k].id, *c = strchr(id, ':');
                if (!c || strncmp(id, kManifestGameKeys[g], (size_t)(c - id)) || kManifestGameKeys[g][c - id]) continue;
                char tp[1400];
                bool dup = false, have_file = false;
                if (selpicksx_path(g, c + 1, tp, sizeof tp)) {
                    FILE *tf = fopen(tp, "rb");
                    have_file = tf != NULL;
                    if (tf) fclose(tf);
                }
                for (u32 j = 0; j < n; j++) dup |= !strcmp(names[j], c + 1);
                if (!dup && !have_file && !selpicksx_failed(g, c + 1) && n < 512) snprintf(names[n], SELP_ID_MAX, "%s", c + 1), list[n] = names[n], n++;
            }
        if (!n) continue;
        if (!(have & (1u << g))) {
            fprintf(stderr, "sysaudio: %s isn't open: %u clips not extracted\n", kManifestGameKeys[g], (unsigned)n);
            continue;
        }
        u32 w = selpicksx_extract(g, list, n, stderr);
        printf("%-9s %3u of %3u picked clips extracted\n", kManifestGameKeys[g], (unsigned)w, (unsigned)n);
    }
    selpicks_free(&t);
    return 0;
}

// --victory [FIGHTER]: the victory motions' sounds into the cache (victoryx.h), then a summary of each game's index
static int victory_mode(const char *only, u32 have)
{
    int bad = 0;
    for (s32 g = 0; g < MGAME_COUNT; g++) {
        if (!(have & (1u << g))) continue;
        s32 n = victoryx_extract_game(g, only, stderr);
        char ip[1200];
        VicTable t;
        vic_init(&t);
        if (n < 0 || !victoryx_index_path(g, ip, sizeof ip) || vic_load(&t, g, ip) <= 0) {
            printf("%-9s victory sounds: not extracted\n", kManifestGameKeys[g]);
            bad = 1;
            vic_free(&t);
            continue;
        }
        s32 sets = 0, with = 0, events = 0;
        for (s32 i = 0; i < t.n; i++) {
            const VicSet *s = &t.set[i];
            sets++, with += s->n > 0, events += s->n;
            printf("  %-9s %-18s %-10s %2d:", kManifestGameKeys[g], s->fighter, s->motion, (int)s->n);
            for (s32 k = 0; k < s->n; k++) printf(" %.2f%s", (double)t.ev[s->first + k].at, t.ev[s->first + k].voice ? "v" : "");
            printf("\n");
        }
        printf("%-9s victory sounds: %d fighters with sounds, %d motions (%d with sounds), %d events -> %s\n", kManifestGameKeys[g], (int)n, (int)sets,
               (int)with, (int)events, ip);
        vic_free(&t);
    }
    return bad;
}

// --loudness: the character select's balance (vicnorm.h): each game's victory sets measured (the cache's table, built and
// stored when missing) and its narrator's name calls, as a TSV on stdout: kind (vic / narr), game, fighter, motion, LUFS,
// peak, the gain the policy gives. Reads the cache only (no game needs to be open).
static int loudness_mode(void)
{
    printf("kind\tgame\tfighter\tmotion\tlufs\tpeak\tgain\n");
    for (s32 g = 0; g < MGAME_COUNT; g++) {
        VnTable t;
        vn_init(&t);
        bool hit = false;
        s32 n = vn_level_game(g, &t, &hit, stderr);
        if (n >= 0) fprintf(stderr, "sysaudio: %s: %d victory sets (%s)\n", kManifestGameKeys[g], (int)n, hit ? "cached" : "measured now");
        for (s32 i = 0; i < t.n; i++) {
            const VnRow *r = &t.row[i];
            printf("vic\t%s\t%s\t%s\t%.2f\t%.4f\t%.3f\n", kManifestGameKeys[g], r->fighter, r->motion, (double)r->lv.lufs, (double)r->lv.peak,
                   (double)vn_gain(r->lv, VN_FIGHTER_LUFS, VN_PEAK_CEILING));
        }
        vn_free(&t);
        char rel[64], dir[1024];
        snprintf(rel, sizeof rel, "%s/sysaudio/names", kManifestGameKeys[g]);
        DIR *d = sm_cache_path(dir, sizeof dir, rel) ? opendir(dir) : NULL;
        for (struct dirent *e; d && (e = readdir(d));) {
            size_t l = strlen(e->d_name);
            if (l < 5 || strcmp(e->d_name + l - 4, ".wav")) continue;
            char path[1400];
            snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
            const char *pp[1] = { path };
            f32 at = 0.0F, gain = 1.0F, rate = 1.0F;
            VnLevel lv = vn_measure_files(pp, &at, &gain, &rate, 1);
            printf("narr\t%s\t%.*s\tname\t%.2f\t%.4f\t%.3f\n", kManifestGameKeys[g], (int)(l - 4), e->d_name, (double)lv.lufs, (double)lv.peak,
                   (double)vn_gain(lv, VN_NARRATOR_LUFS, VN_NARRATOR_PEAK));
        }
        if (d) closedir(d);
    }
    return 0;
}

// --css-mix DIR LIST: the select screen's balance heard offline (uiplayer.h on its own mixers, nothing audible): each
//   "game:fighter" (or "game:fighter~N": in costume N; "/motion" after it: that select motion) of the comma-separated LIST locked in alone (the announcer's call and its default select motion's
//   sounds, as the app plays them), with the balance off ("before"), its levels alone ("level": no duck, no room) and all
//   of it ("after"). Writes DIR/<game>_<fighter>_{before,after}.wav,
//   DIR/sequence_{before,after}.wav (every fighter in turn, 3.5 s apart) and prints per fighter the narrator's and the
//   fighters' loudness (each stem alone), their gap and the duck's depth.
#define CSSMIX_SECONDS 6.0
#define CSSMIX_STEP 3.5
static char s_cssmix_motion[24];   // "game:fighter/motion": the select motion asked (else the game's default)
static bool cssmix_motion(void *user, s32 port, s32 game, const char *fighter, char *motion, size_t n)
{
    (void)user, (void)port, (void)game, (void)fighter;
    if (!s_cssmix_motion[0]) return false;
    snprintf(motion, n, "%s", s_cssmix_motion);
    return true;
}

static int cssmix_mode(const char *dir, const char *list)
{
    char spec[2048];
    snprintf(spec, sizeof spec, "%s", list);
    char *item[64];
    s32 n = 0;
    for (char *t = strtok(spec, ","); t && n < 64; t = strtok(NULL, ",")) item[n++] = t;
    if (!n || !sm_cache_mkdirs(dir)) return 2;
    const u32 len = (u32)(CSSMIX_SECONDS * AU_RATE), step = (u32)(CSSMIX_STEP * AU_RATE);
    const u32 seq_len = step * (u32)(n - 1) + len;
    f32 *seq = malloc(sizeof(f32) * 2 * seq_len), *nar = malloc(sizeof(f32) * 2 * len), *fig = malloc(sizeof(f32) * 2 * len),
        *mix = malloc(sizeof(f32) * 2 * len);
    if (!seq || !nar || !fig || !mix) return 2;
    printf("game\tfighter\tpass\tnarrator_lufs\tfighters_lufs\tgap_lu\tfighters_peak\tduck_db\n");
    static const char *const kPass[4] = { "before", "level", "after", "room" };   // off; the levels alone; all on; no duck
    for (s32 pass = 0; pass < 4; pass++) {
        memset(seq, 0, sizeof(f32) * 2 * seq_len);
        for (s32 i = 0; i < n; i++) {
            char g[16] = "", f[48] = "";
            if (sscanf(item[i], "%15[^:]:%47s", g, f) != 2 || selpicks_game(g) < 0) {
                fprintf(stderr, "sysaudio: --css-mix: \"%s\" isn't game:fighter\n", item[i]);
                continue;
            }
            s32 costume = -1;   // "game:fighter~N": the fighter in costume N (the game's own number: its own call and voice)
            char *sl = strchr(f, '/');
            s_cssmix_motion[0] = 0;
            if (sl) *sl = 0, snprintf(s_cssmix_motion, sizeof s_cssmix_motion, "%s", sl + 1);
            char *tl = strchr(f, '~');
            if (tl) *tl = 0, costume = atoi(tl + 1);
            UiPlayer *p = uiplayer_create();
            uiplayer_set_balance(p, (UiPlayerBalance){ pass > 0, pass == 2, pass >= 2 });
            uiplayer_volumes(p, 1.0F, 1.0F);
            uiplayer_load_picks(p, sm_data_dir(), NULL);
            uiplayer_set_motion_fn(p, cssmix_motion, NULL);
            memset(nar, 0, sizeof(f32) * 2 * len), memset(fig, 0, sizeof(f32) * 2 * len);
            uiplayer_render_parts(p, nar, fig, AU_RATE / 10);   // (the mixers' fade-in)
            memset(nar, 0, sizeof(f32) * 2 * len), memset(fig, 0, sizeof(f32) * 2 * len);
            uiplayer_play_fighter_costume(p, UISND_CSS_SELECT, 0, selpicks_game(g), f, costume);
            if (costume >= 0) snprintf(f + strlen(f), sizeof f - strlen(f), "_c%02d", (int)costume);
            if (s_cssmix_motion[0]) snprintf(f + strlen(f), sizeof f - strlen(f), "_%s", s_cssmix_motion);
            f32 duck = 1.0F;
            for (u32 at = 0; at < len; at += 256) {
                u32 k = len - at < 256 ? len - at : 256;
                uiplayer_render_parts(p, nar + 2 * at, fig + 2 * at, k);
                if (uiplayer_duck_gain(p) < duck) duck = uiplayer_duck_gain(p);
            }
            uiplayer_destroy(p);
            f32 np = 0, fp = 0;
            f32 nl = au_lufs_f32(nar, len, 2, AU_RATE, &np), fl = au_lufs_f32(fig, len, 2, AU_RATE, &fp);
            for (u32 k = 0; k < 2 * len; k++) {
                mix[k] = nar[k] + fig[k];
                seq[2 * (size_t)step * i + k] += mix[k];
            }
            char path[1400];
            snprintf(path, sizeof path, "%s/%s_%s_%s.wav", dir, g, f, kPass[pass]);
            if (pass == 0 || pass == 2) au_wav_write_f32(path, mix, len, 2, AU_RATE);
            printf("%s\t%s\t%s\t%.1f\t%.1f\t%.1f\t%.2f\t%.1f\n", g, f, kPass[pass], (double)nl, (double)fl, (double)(nl - fl),
                   (double)fp, (double)(20.0F * log10f(duck)));
        }
        char path[1400];
        snprintf(path, sizeof path, "%s/sequence_%s.wav", dir, kPass[pass]);
        for (u32 k = 0; k < 2 * seq_len; k++) seq[k] = seq[k] > 0.99F ? 0.99F : seq[k] < -0.99F ? -0.99F : seq[k];
        if (pass == 0 || pass == 2) au_wav_write_f32(path, seq, seq_len, 2, AU_RATE);
    }
    free(seq), free(nar), free(fig), free(mix);
    return 0;
}

// --victory-fx [FIGHTER]: the victory motions' effects and objects into the cache (vicfxindex.h), then a summary of each
// game's index (SM_VICFX_DUMP=1 also prints every cosmetic command the walk meets)
static int victory_fx_mode(const char *only, u32 have)
{
    int bad = 0;
    for (s32 g = 0; g < MGAME_COUNT; g++) {
        if (!(have & (1u << g)) || !vicfx_collector(g)) continue;
        s32 n = vicfx_extract_game(g, only, stderr);
        char ip[1200];
        VicFxTable t;
        vicfx_table_init(&t);
        if (n < 0 || !vicfx_index_path(g, ip, sizeof ip) || vicfx_table_load(&t, g, ip) <= 0) {
            printf("%-9s victory fx: not extracted\n", kManifestGameKeys[g]);
            bad = 1;
            vicfx_table_free(&t);
            continue;
        }
        s32 with = 0, events = 0;
        for (s32 i = 0; i < t.n; i++) {
            const VicFxSet *s = &t.set[i];
            with += s->n > 0, events += s->n;
            if (!s->n) continue;
            printf("  %-9s %-10s %-10s %2d:", kManifestGameKeys[g], s->fighter, s->motion, (int)s->n);
            for (s32 k = 0; k < s->n; k++) {
                const VicFxEv *e = &t.ev[s->first + k];
                printf(" %s@%g", kVicFxKindNames[e->kind], (double)e->frame);
                if (e->kind == VICFX_EFFECT) printf("(%#x b%d)", (unsigned)e->id, (int)e->bone);
                else if (e->kind != VICFX_PART_REVERT && e->kind != VICFX_PART_REMOVE) printf("(%d,%d)", (int)e->a, (int)e->b);
            }
            printf("\n");
        }
        printf("%-9s victory fx: %d fighters with events, %d motions (%d with events), %d events -> %s\n", kManifestGameKeys[g], (int)n, (int)t.n,
               (int)with, (int)events, ip);
        vicfx_table_free(&t);
    }
    return bad;
}

static int fighters_mode(const char *dir, u32 have)
{
    static AuMixer mix;
    AuSetup st;
    memset(&st, 0, sizeof st);
    st.stage = -1;
    for (s32 i = 0; i < AU_SETUP_FIGHTERS; i++) st.fighter_kinds[i] = -1;
    if (have & (1u << MGAME_MELEE)) fighters_melee(dir, &mix);
    if (have & (1u << MGAME_BRAWL)) fighters_brawl(dir, &mix, &st);
    if (have & (1u << MGAME_SM4SH)) fighters_sm4sh(dir, &mix, &st);
    if (have & (1u << MGAME_ULTIMATE)) fighters_ult(dir, &mix, &st);
    return 0;
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    const char *games_arg = "ssb64,melee,brawl,sm4sh,ultimate", *root = NULL, *fighters_dir = NULL, *picks_file = NULL;
    bool picks = false, victory = false;
    const char *victory_only = NULL;
    bool victory_fx = false;
    bool calls_only = false, ui_only = false;
    for (int i = 1; i < argc; i++) {
        if (gamedata_arg(&paths, argc, argv, &i)) continue;
        if (sm_cache_arg(argc, argv, &i)) continue;
        if (!strcmp(argv[i], "--games") && i + 1 < argc) games_arg = argv[++i];
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) root = argv[++i];
        else if (!strcmp(argv[i], "--calls-only")) calls_only = true;
        else if (!strcmp(argv[i], "--ui-only")) ui_only = true;
        else if (!strcmp(argv[i], "--fighters") && i + 1 < argc) fighters_dir = argv[++i];
        else if (!strcmp(argv[i], "--wanted") && i + 1 < argc) wanted_load(argv[++i]);
        else if (!strcmp(argv[i], "--victory-fx")) victory_fx = true, victory_only = i + 1 < argc && argv[i + 1][0] != '-' ? argv[++i] : NULL;
        else if (!strcmp(argv[i], "--victory")) victory = true, victory_only = i + 1 < argc && argv[i + 1][0] != '-' ? argv[++i] : NULL;
        else if (!strcmp(argv[i], "--loudness")) return loudness_mode();
        else if (!strcmp(argv[i], "--css-mix") && i + 2 < argc) return cssmix_mode(argv[i + 1], argv[i + 2]);
        else if (!strcmp(argv[i], "--picks")) picks = true, picks_file = i + 1 < argc && argv[i + 1][0] != '-' ? argv[++i] : NULL;
        else {
            fprintf(stderr, "usage: sysaudio " GAMEDATA_USAGE " " SM_CACHE_USAGE " [--games LIST] [--calls-only | --ui-only | --fighters DIR [--wanted FILE] | --picks [FILE] | --victory [FIGHTER] | --victory-fx [FIGHTER] | --loudness | --css-mix DIR GAME:FIGHTER,...] [--out DIR]\n");
            return 2;
        }
    }
    u32 want = gamedata_parse_games(games_arg);
    u32 have = gamedata_open(&paths, want);
    if (fighters_dir) return fighters_mode(fighters_dir, have);
    if (picks) return picks_mode(picks_file, have);
    if (victory) return victory_mode(victory_only, have);
    if (victory_fx) return victory_fx_mode(victory_only, have);
    // the menus' sounds (uisndx.h): every game's catalogued candidates under ui/
    for (s32 g = 0; g < MGAME_COUNT && !calls_only; g++) {
        if (!(have & (1u << g))) continue;
        char dir[1024], rel[64];
        snprintf(rel, sizeof rel, "%s/sysaudio", kManifestGameKeys[g]);
        if (root) snprintf(dir, sizeof dir, "%s/%s", root, rel);
        else if (!sm_cache_path(dir, sizeof dir, rel)) continue;
        u32 n = uisndx_extract_game(g, dir, stderr);
        printf("%-9s %3u menu sounds  -> %s/ui\n", kManifestGameKeys[g], (unsigned)n, dir);
    }
    if (ui_only) return 0;
    {   // the rosters (the name calls)
        char mpath[4300], err[256];
        snprintf(mpath, sizeof mpath, "%s/fighters.toml", sm_data_dir());
        if (manifest_load(&s_manifest, mpath, err, sizeof err)) fprintf(stderr, "sysaudio: manifest: %s\n", err);
        else if (have && session_content_load(&s_content, &s_manifest, have, err, sizeof err)) fprintf(stderr, "sysaudio: content: %s\n", err);
        else s_have_content = have != 0;
        if (!s_have_content) fprintf(stderr, "sysaudio: no roster: no name calls\n");
    }
    int bad = 0;
    static AuMixer mix;
    AuSetup st;
    memset(&st, 0, sizeof st);
    st.music = true;   // the stage's game: its narrator (no stage name: no music)
    st.stage = -1;
    for (s32 i = 0; i < AU_SETUP_FIGHTERS; i++) st.fighter_kinds[i] = -1;
    Out o;
    if (have & (1u << MGAME_SSB64)) {
        prepare_mixer(&mix);
        Ssb64Audio *a = ssb64_audio_create(&mix, &st);
        s_busy = (s32(*)(const void *))ssb64_audio_players;
        if (a && open_out(&o, root, "ssb64")) {
            AuGame g = ssb64_audio_game(a);
            u32 c = render_calls(&o, &mix, &g, SM_GAME_SSB64);
            s_names = render_names(&o, &mix, &g, MGAME_SSB64, &s_nfighters);
            if (!calls_only) ssb64_fgms(&o, &mix, &g, a);
            close_out(&o, "SSB64", c);
            bad |= !c;
        }
        ssb64_audio_destroy(a);
        s_busy = NULL;
    }
    if (have & (1u << MGAME_MELEE)) {
        prepare_mixer(&mix);
        MeleeAudioSetup ms;
        memset(&ms, 0, sizeof ms);
        ms.stage = "battle";   // (a Melee stage: its narrator's banks)
        for (s32 i = 0; i < 8; i++) ms.fighter_kinds[i] = -1;
        MeleeAudio *a = melee_audio_create(&mix, &ms);
        s_busy = (s32(*)(const void *))melee_audio_active;
        if (a && open_out(&o, root, "melee")) {
            AuGame g = melee_audio_game(a);
            u32 c = render_calls(&o, &mix, &g, SM_GAME_MELEE);
            s_names = render_names(&o, &mix, &g, MGAME_MELEE, &s_nfighters);
            static const char *const kBanks[] = { "nr_name", "nr_vs", "nr_1p", "nr_title", "nr_select", "main" };
            for (u32 b = 0; !calls_only && b < SM_ARRAY_COUNT(kBanks); b++) melee_audio_export_bank(a, kBanks[b], export_fn, &o);
            close_out(&o, "Melee", c);
            bad |= !c;
        }
        melee_audio_destroy(a);
        s_busy = NULL;
    }
    if (have & (1u << MGAME_BRAWL)) {
        prepare_mixer(&mix);
        BrawlAudio *a = brawl_audio_create(&mix, &st);
        if (a && open_out(&o, root, "brawl")) {
            AuGame g = brawl_audio_game(a);
            u32 c = render_calls(&o, &mix, &g, SM_GAME_BRAWL);
            s_names = render_names(&o, &mix, &g, MGAME_BRAWL, &s_nfighters);
            static const struct { const char *prefix, *group; } kSets[] = {
                { "snd_se_narration_", "narration" }, { "snd_se_system_", "system" },
                { "snd_se_common_", "common" },       { "snd_se_menu_", "menu" },
            };
            for (u32 k = 0; !calls_only && k < SM_ARRAY_COUNT(kSets); k++) brawl_audio_export_prefix(a, kSets[k].prefix, kSets[k].group, export_fn, &o);
            close_out(&o, "Brawl", c);
            bad |= !c;
        }
        brawl_audio_destroy(a);
    }
    if (have & (1u << MGAME_SM4SH)) {
        prepare_mixer(&mix);
        Sm4shAudio *a = sm4sh_audio_create(&mix, &st);
        if (a && open_out(&o, root, "sm4sh")) {
            AuGame g = sm4sh_audio_game(a);
            u32 c = render_calls(&o, &mix, &g, SM_GAME_SM4SH);
            s_names = render_names(&o, &mix, &g, MGAME_SM4SH, &s_nfighters);
            static const char *const kBanks[] = {
                "sound/se/snd_se_narration_common.nus3bank", "sound/se/snd_se_narration_menu.nus3bank",
                "sound/se/snd_se_narration_characall.nus3bank",
                // the DLC fighters' names, a bank each
                "sound/se/snd_se_narration_characall_Mewtwo.nus3bank", "sound/se/snd_se_narration_characall_Lucas.nus3bank",
                "sound/se/snd_se_narration_characall_Roy.nus3bank", "sound/se/snd_se_narration_characall_Ryu.nus3bank",
                "sound/se/snd_se_narration_characall_Cloud.nus3bank", "sound/se/snd_se_narration_characall_Kamui.nus3bank",
                "sound/se/snd_se_narration_characall_Bayonetta.nus3bank",
                "sound/se/snd_se_menu.nus3bank", "sound/se/snd_se_menu2.nus3bank",
                "sound/se/snd_se_Result.nus3bank",
                "sound/se/snd_se_joucyu.nus3bank",
            };
            for (u32 b = 0; !calls_only && b < SM_ARRAY_COUNT(kBanks); b++)
                if (!sm4sh_audio_export_bank(a, kBanks[b], export_fn, &o)) fprintf(stderr, "sysaudio: Smash 4: no %s\n", kBanks[b]);
            close_out(&o, "Smash 4", c);
            bad |= !c;
        }
        sm4sh_audio_destroy(a);
    }
    if (have & (1u << MGAME_ULTIMATE)) {
        prepare_mixer(&mix);
        UltAudio *a = ult_audio_create(&mix, &st);
        if (a && open_out(&o, root, "ultimate")) {
            AuGame g = ult_audio_game(a);
            u32 c = render_calls(&o, &mix, &g, SM_GAME_ULTIMATE);
            s_names = render_names(&o, &mix, &g, MGAME_ULTIMATE, &s_nfighters);
            static const char *const kBanks[] = {
                "sound/bank/narration/vc_narration_common", "sound/bank/narration/vc_narration_common_append_01",
                "sound/bank/narration/vc_narration_characall",
                // the DLC fighters' names, a bank each
                "sound/bank/narration/vc_narration_characall_packun", "sound/bank/narration/vc_narration_characall_jack",
                "sound/bank/narration/vc_narration_characall_brave", "sound/bank/narration/vc_narration_characall_buddy",
                "sound/bank/narration/vc_narration_characall_dolly", "sound/bank/narration/vc_narration_characall_master",
                "sound/bank/narration/vc_narration_characall_tantan", "sound/bank/narration/vc_narration_characall_pickel",
                "sound/bank/narration/vc_narration_characall_edge", "sound/bank/narration/vc_narration_characall_element",
                "sound/bank/narration/vc_narration_characall_demon", "sound/bank/narration/vc_narration_characall_trail",
                "sound/bank/common/se_common",
            };
            for (u32 b = 0; !calls_only && b < SM_ARRAY_COUNT(kBanks); b++)
                if (!ult_audio_export_bank(a, kBanks[b], export_fn, &o)) fprintf(stderr, "sysaudio: Ultimate: no %s\n", kBanks[b]);
            close_out(&o, "Ultimate", c);
            bad |= !c;
        }
        ult_audio_destroy(a);
    }
    return bad ? 1 : 0;
}
