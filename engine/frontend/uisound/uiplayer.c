// uiplayer.c — see uiplayer.h. Presentation only; logs to stderr (no SDL).
#include "uiplayer.h"
#include "au_own.h"

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "au_clip.h"
#include "brawl_audio.h"
#include "fsession.h"
#include "gamedata.h"
#include "manifest.h"
#include "selpicks.h"
#include "selpicksx.h"
#include "sm_cache.h"
#include "sm_lock.h"
#include "uisndx.h"
#include "victory.h"
#include "vicnorm.h"
#include "victoryx.h"

#define UIP_OWN_UNBOUND (-3)   // UiPlayer.own: not looked up yet (own_bind)
#define UIP_CLIPS 2048   // the map's layers, then fighters' name calls, the select sounds' picks and the victory clips
#define UIP_SLOTS (VIC_SET_MAX + 1)   // sounds one play holds (an action's layers 4; picks 16; a victory motion's 32, + the call)
#define UIP_GROUPS 32                                  // plays still sounding or waiting (a play: an action's layers)
#define CUT_FRAMES (AU_RATE / 100)   // an action's last sound cut short over 10 ms
#define UIP_NARR 8                   // narrator calls tracked at once for the duck
#define UIP_ENV_HZ 100               // the name calls' level windows (10 ms)
#define UIP_CHUNK 128                // frames rendered between the duck's (and the delays') updates (2.7 ms)

typedef struct UipClip {
    char src[UISND_REF_MAX + 16];   // "<game>:<name>" or the file's path
    s32 game;                       // ManifestGame for a game's sound, -1 a file
    char name[UISND_REF_MAX];
    s16 *data;
    AuPcm pcm;
    bool loaded, failed;            // failed: a file that doesn't decode, a name nothing has (logged once)
    s8 narr;                        // a name call's game (ManifestGame: its narrator's live effects), -1 none
    bool pick;                      // a select-sound pick (selpicksx.h): game/name below, a file in the cache's picks/
    bool vic;                       // a victory clip (victory.h): its file in the cache's victory/ (decoded at its first play)
    u8 pgame;
    char pname[SELP_ID_MAX];
    f32 *envl;                      // a name call's level (RMS) per UIP_ENV_HZ window: the duck's sidechain
    u32 env_n, env_hop;             // its windows, frames of the clip per window
} UipClip;

// One play of an action: its layers' voices, those still waiting for their delay.
typedef struct UipGroup {
    u32 id;                         // the handle (0 free)
    s32 action;
    s32 port;                       // a fighter's picks: the player (-1 not)
    u32 voice[UIP_SLOTS];
    u8 fm[UIP_SLOTS];               // the slot plays on the fighters' mixer (fmix), else the menus' (mix)
    s32 wait_clip[UIP_SLOTS];       // a delayed sound's clip (-1 none) ...
    u64 wait_at[UIP_SLOTS];         // ... and the frame it starts at
    f32 wait_vol[UIP_SLOTS], wait_rate[UIP_SLOTS];
} UipGroup;

struct UiPlayer {
    AuMixer mix;
    UiSndMap map;
    UipClip clip[UIP_CLIPS];
    s32 nclips;
    s32 of[UISND_COUNT];            // each action's first usable layer's clip (-1 none: unset, "none" or unusable)
    s32 lay[UISND_COUNT][UISND_LAYERS];   // each layer's clip (-1 none; UIP_NAME: the fighter's name call)
    f32 lay_vol[UISND_COUNT][UISND_LAYERS], lay_delay[UISND_COUNT][UISND_LAYERS];
    s32 nlay[UISND_COUNT];
    bool silenced[UISND_COUNT];     // set to "none" (no fallback)
    u32 last[UISND_COUNT];          // each action's last play (a group id)
    UipGroup group[UIP_GROUPS];
    u32 next_id;
    u64 frames;                     // frames rendered (the delays' clock)
    SelPicks picks;                 // data/css/select_sounds.toml (selpicks.h): a locked fighter's own sounds
    u32 last_pick[8];               // each player's last picks or victory play (a group id)
    bool name_replaced;             // a theme's narrator says the name (uiplayer_set_name_replaced): no name call here
    f32 name_replaced_s;            // ... and its length: the picks' and the victory sounds' wait
    f32 sel_delay[8];               // each player's last victory play's shift (s: the call's length + the gap), 0 none
    VicTable vic;                   // the victory sounds' indices (<cache>/<game>/sysaudio/victory/index.tsv)
    s8 vic_state[MGAME_COUNT];      // 1 read, 0 not yet, -1 missing or stale (extracted by uiplayer_poll, once a run)
    u32 vic_tried;                  // games whose extraction ran (or failed) this run
    pthread_t vic_th;               // the extraction's worker (one game at a time)
    s32 vic_busy;                   // the game it extracts, -1 none
    volatile s32 vic_done;          // set by the worker when it's over (its result + 2)
    UiPlayerMotionFn motion_fn;     // the fighter's select motion (the live model's)
    void *motion_user;
    u32 rng;                        // a victory sound's random choice (presentation only)
    u32 ptried;                     // games whose missing picks were extracted (or tried) this load
    u8 local;
    u32 tried;                      // games uiplayer_poll extracted (or tried) this run
    UiPlayerStatus st;
    // the narrators' live effects on the name calls (the extracted clips are dry): Brawl's AUX A/B/C
    // announcer group; the mixer's buses, acquired on the first call of that game (0 none)
    u8 aux_brawl[3];
    bool aux_tried[MGAME_COUNT];
    // the balance (uiplayer.h UiPlayerBalance; vicnorm.h): the fighters' sounds on their own mixer, rendered x the headroom
    // and the duck's gain, sending to one room bus
    UiPlayerBalance bal;
    AuMixer fmix;
    u8 room;                        // fmix's room bus (0 none)
    f32 duck;                       // the duck's gain now (1: none)
    u32 duck_hold;                  // frames the duck stays down after the narrator was last heard
    u32 narr_voice[UIP_NARR];       // the narrator's calls sounding (mix's handles) and their clips: the sidechain
    s32 narr_clip[UIP_NARR];
    VnTable norm;                   // the fighters' sets' levels (the cache's tables, the sets measured at their first play)
    s8 norm_state[MGAME_COUNT];     // 0 nothing to read, 1 a victory index read: its table wanted, 2 its table merged
    pthread_t norm_th;              // the table's worker (one game at a time)
    s32 norm_busy;                  // the game it reads or measures, -1 none
    volatile s32 norm_done;         // set by the worker when it's over (rows + 2)
    VnTable norm_out;               // the worker's result
    s32 call_costume;               // the costume of the fighter being played (its own name call first), -1 none
    s32 own[2][MGAME_COUNT];        // pause / unpause unset in the map: each game's own catalogued sound (uiplayer_play_own), -1 none
};

UiPlayer *uiplayer_create(void)
{
    AU_OWN();
    UiPlayer *p = calloc(1, sizeof *p);
    if (!p) return NULL;
    au_mix_init(&p->mix);
    uisnd_map_init(&p->map);
    p->local = 0xFF;
    selpicks_init(&p->picks);
    vic_init(&p->vic);
    p->vic_busy = -1;
    p->call_costume = -1;
    p->rng = 0x9E3779B9u;
    for (s32 a = 0; a < UISND_COUNT; a++) p->of[a] = -1;
    for (s32 i = 0; i < 2; i++)
        for (s32 gm = 0; gm < MGAME_COUNT; gm++) p->own[i][gm] = UIP_OWN_UNBOUND;
    au_mix_init(&p->fmix);
    static const AuAuxDesc kRoom = { { { AU_AUX_AX_REVERB, { UIPLAYER_ROOM_PREDELAY, UIPLAYER_ROOM_TIME, UIPLAYER_ROOM_COLORATION,
                                                             UIPLAYER_ROOM_DAMPING, UIPLAYER_ROOM_CROSSTALK, 1.0F } } }, 1.0F };
    p->room = au_aux_acquire(&p->fmix, &kRoom);
    p->bal = (UiPlayerBalance){ true, true, true };
    p->duck = 1.0F;
    vn_init(&p->norm);
    vn_init(&p->norm_out);
    p->norm_busy = -1;
    return p;
}

#define UIP_NAME (-2)   // a layer that plays the picked fighter's name call

static void clips_free(UiPlayer *p)
{
    au_voice_kill_all(&p->mix);
    au_voice_kill_all(&p->fmix);
    for (s32 i = 0; i < p->nclips; i++) free(p->clip[i].data), free(p->clip[i].envl);
    memset(p->clip, 0, sizeof p->clip);
    p->nclips = 0;
    memset(p->last, 0, sizeof p->last);
    memset(p->last_pick, 0, sizeof p->last_pick);
    memset(p->sel_delay, 0, sizeof p->sel_delay);
    memset(p->group, 0, sizeof p->group);
    memset(p->narr_voice, 0, sizeof p->narr_voice);
}

void uiplayer_destroy(UiPlayer *p)
{
    AU_OWN();
    if (!p) return;
    u32 n = 0;
    for (s32 a = 0; a < UISND_COUNT; a++) n += p->st.played[a];
    if (p->vic_busy >= 0) {   // (an extraction still running: it stops after its fighter)
        victoryx_stop(true);
        pthread_join(p->vic_th, NULL);
        victoryx_stop(false);
    }
    if (p->norm_busy >= 0) pthread_join(p->norm_th, NULL);
    for (s32 k = 0; k < 3; k++) au_aux_release(&p->mix, p->aux_brawl[k]);
    au_aux_release(&p->fmix, p->room);
    fprintf(stderr, "uisound: %u menu sounds played (%u cancelled by rollback, %u with nothing to play); %u clips, %u missing\n", n,
            p->st.cancelled, p->st.silent, p->st.clips, p->st.missing);
    clips_free(p);
    selpicks_free(&p->picks);
    vic_free(&p->vic);
    vn_free(&p->norm);
    vn_free(&p->norm_out);
    free(p);
}

// --- loading ---------------------------------------------------------------------------------------------

static u8 *read_file(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    u8 *b = len > 0 && len < (64 << 20) ? malloc((size_t)len) : NULL;
    if (b && fread(b, 1, (size_t)len, f) != (size_t)len) free(b), b = NULL;
    fclose(f);
    *n = b ? (size_t)len : 0;
    return b;
}

// The extracted file of a game's sound in the cache: ui/index.tsv by name, else sysaudio/index.tsv by name (or
// "<group>/<name>"). False if neither lists it.
static bool cache_file(s32 game, const char *name, char *out, size_t n)
{
    char rel[400], dir[1024], line[2048];
    snprintf(rel, sizeof rel, "%s/sysaudio", kManifestGameKeys[game]);
    if (!sm_cache_path(dir, sizeof dir, rel)) return false;
    static const char *const kIdx[2] = { "ui/index.tsv", "index.tsv" };
    for (s32 k = 0; k < 2; k++) {
        char ip[1100];
        snprintf(ip, sizeof ip, "%s/%s", dir, kIdx[k]);
        FILE *f = fopen(ip, "r");
        if (!f) continue;
        bool found = false;
        while (!found && fgets(line, sizeof line, f)) {
            char *col[3] = { line, NULL, NULL };
            for (s32 c = 1; c < 3; c++) {
                char *t = col[c - 1] ? strchr(col[c - 1], '\t') : NULL;
                if (t) *t = 0, col[c] = t + 1;
            }
            if (!col[1] || !col[2]) continue;
            char *nl = strpbrk(col[2], "\t\r\n");
            if (nl) *nl = 0;
            if (k == 0 && !strcmp(col[1], name)) {   // action, name, file
                snprintf(out, n, "%s/ui/%s", dir, col[2]);
                found = true;
            } else if (k == 1) {                     // group, name, ...
                char gn[600];
                snprintf(gn, sizeof gn, "%s/%s", col[0], col[1]);
                if (!strcmp(col[1], name) || !strcmp(gn, name)) {
                    snprintf(out, n, "%s/%s/%s.wav", dir, col[0], col[1]);
                    found = true;
                }
            }
        }
        fclose(f);
        if (found) return true;
    }
    return false;
}

static void decode(UipClip *c, const char *path)
{
    size_t n = 0;
    u8 *b = read_file(path, &n);
    u32 frames = 0, ch = 0, rate = 0;
    s16 *pcm = b ? au_clip_decode(b, n, &frames, &ch, &rate) : NULL;
    free(b);
    if (!pcm || !frames) {
        free(pcm);
        c->failed = true;
        fprintf(stderr, "uisound: %s: %s\n", c->src, b ? "doesn't decode" : "can't read");
        return;
    }
    c->data = pcm;
    c->pcm = (AuPcm){ pcm, frames, rate, (u8)ch, 0, 0 };
    c->loaded = true;
}

// Load what can be loaded now (a game's sound the cache lacks waits for uiplayer_poll).
static void clip_load(UipClip *c)
{
    if (c->loaded || c->failed) return;
    if (c->game < 0) {
        decode(c, c->name);
        return;
    }
    char path[1400];
    if (cache_file(c->game, c->name, path, sizeof path)) decode(c, path);
}

static s32 clip_for(UiPlayer *p, const char *ref, const char *dir)
{
    s32 game = -1;
    char name[UISND_REF_MAX];
    UiSndRefKind k = uisnd_ref_parse_ref(ref, dir, &game, name, sizeof name);
    if (k == UISND_REF_NAME) return UIP_NAME;
    if (k == UISND_REF_NONE) return -1;
    char src[sizeof p->clip[0].src];
    if (k == UISND_REF_GAME) snprintf(src, sizeof src, "%s:%s", kManifestGameKeys[game], name);
    else snprintf(src, sizeof src, "%s", name);
    for (s32 i = 0; i < p->nclips; i++)
        if (!strcmp(p->clip[i].src, src)) return i;
    if (p->nclips >= UIP_CLIPS) return -1;
    UipClip *c = &p->clip[p->nclips];
    memset(c, 0, sizeof *c);
    snprintf(c->src, sizeof c->src, "%s", src);
    snprintf(c->name, sizeof c->name, "%s", name);
    c->game = k == UISND_REF_GAME ? game : -1;
    clip_load(c);
    return p->nclips++;
}

static void count(UiPlayer *p)
{
    p->st.clips = p->st.missing = 0;
    for (s32 i = 0; i < p->nclips; i++) {
        if (p->clip[i].loaded) p->st.clips++;
        else p->st.missing++;
    }
}

static void picks_bind(UiPlayer *p);

void uiplayer_set_map(UiPlayer *p, const UiSndMap *m)
{
    AU_OWN();
    if (!p || !m) return;
    clips_free(p);
    p->map = *m;
    for (s32 a = 0; a < UISND_COUNT; a++) {
        const UiSndEntry *e = &m->e[a];
        p->silenced[a] = e->set && !strcmp(e->ref, "none") && !e->nmore;
        UiSndLayer l[UISND_LAYERS];
        s32 n = uisnd_layers(e, l);
        p->of[a] = -1;
        p->nlay[a] = 0;
        for (s32 i = 0; i < n; i++) {
            s32 c = clip_for(p, l[i].ref, e->dir);
            if (c == -1) {
                if (strcmp(l[i].ref, "none") && l[i].ref[0])
                    fprintf(stderr, "uisound: %s = \"%s\": neither \"<game>:<name>\", \"name\" nor a WAV/OGG/MP3 file\n", kUiSndActionNames[a], l[i].ref);
                continue;
            }
            s32 k = p->nlay[a]++;
            p->lay[a][k] = c, p->lay_vol[a][k] = l[i].volume, p->lay_delay[a][k] = l[i].delay;
            if (p->of[a] == -1) p->of[a] = c;
        }
    }
    // the games' own pause / unpause sounds: bound for each open game when the player is idle (own_bind, from uiplayer_poll)
    for (s32 i = 0; i < 2; i++)
        for (s32 gm = 0; gm < MGAME_COUNT; gm++) p->own[i][gm] = UIP_OWN_UNBOUND;
    picks_bind(p);   // (the clips were freed with the old map: the select sounds' again)
    count(p);
}

void uiplayer_load_maps(UiPlayer *p, const char *data_dir, const char *user_dir)
{
    AU_OWN();
    UiSndMap m;
    uisnd_map_init(&m);
    const char *dirs[2] = { data_dir, user_dir };
    for (s32 i = 0; i < 2; i++) {
        if (!dirs[i] || !dirs[i][0]) continue;
        char err[256] = "";
        int r = uisnd_map_load_dir(&m, dirs[i], err, sizeof err);
        if (r < 0) fprintf(stderr, "uisound: %s/ui_sounds.toml: %s (not used)\n", dirs[i], err);
        else if (r > 0) fprintf(stderr, "uisound: %s/ui_sounds.toml\n", dirs[i]);
    }
    uiplayer_set_map(p, &m);
    for (s32 a = 0; a < UISND_COUNT; a++) {
        const char *s = uiplayer_source(p, a);
        fprintf(stderr, "uisound:   %-12s %s%s%s\n", kUiSndActionNames[a], s ? s : "(silent)", p->nlay[a] > 1 ? " (+ more layers)" : "",
                p->of[a] >= 0 && !p->clip[p->of[a]].loaded ? " (not extracted yet)" : "");
    }
}

void uiplayer_set_local(UiPlayer *p, u8 streams)
{
    AU_OWN();
    if (p) p->local = streams;
}

// --- playing ---------------------------------------------------------------------------------------------

// The action's clip after its fallbacks, -1 none; *played gets the action whose entry it is.
static s32 resolve(const UiPlayer *p, s32 action, s32 *played)
{
    for (s32 a = action, hops = 0; a >= 0 && hops < UISND_COUNT; a = uisnd_fallback(a), hops++) {
        if (p->silenced[a]) return -1;
        if (p->of[a] != -1) {
            *played = a;
            return p->of[a];
        }
        if (p->map.e[a].set) return -1;   // set to something unusable: silent, not another action's
    }
    return -1;
}

const char *uiplayer_source(const UiPlayer *p, s32 action)
{
    AU_OWN();
    s32 a = action;
    s32 c = p && action >= 0 && action < UISND_COUNT ? resolve(p, action, &a) : -1;
    return c >= 0 ? p->clip[c].src : c == UIP_NAME ? "name" : NULL;
}

// A name call's level per 10 ms window (RMS of its channels, full scale 1): what the duck listens to.
static void name_envelope(UipClip *c)
{
    const u32 ch = c->pcm.channels == 2 ? 2 : 1, hop = c->pcm.rate / UIP_ENV_HZ ? c->pcm.rate / UIP_ENV_HZ : 1;
    const u32 n = (c->pcm.frames + hop - 1) / hop;
    c->envl = n ? malloc(sizeof(f32) * n) : NULL;
    if (!c->envl) return;
    for (u32 w = 0; w < n; w++) {
        f64 acc = 0.0;
        u32 a = w * hop, b = a + hop < c->pcm.frames ? a + hop : c->pcm.frames;
        for (size_t i = (size_t)a * ch; i < (size_t)b * ch; i++) acc += (f64)c->data[i] * c->data[i];
        c->envl[w] = (f32)sqrt(acc / (f64)((b - a) * ch)) / 32768.0F;
    }
    c->env_n = n, c->env_hop = hop;
}

// A fighter's name call (its game's narrator, the sysaudio names/<id>.wav clip): a clip, loaded the first time, -1 none.
// quiet: a missing file isn't logged (a costume's own call, which most costumes lack).
static s32 name_clip_file(UiPlayer *p, s32 game, const char *fighter, bool quiet)
{
    if (game < 0 || game >= MGAME_COUNT || !fighter || !fighter[0]) return -1;
    char src[sizeof p->clip[0].src];
    snprintf(src, sizeof src, "name:%s:%s", kManifestGameKeys[game], fighter);
    for (s32 i = 0; i < p->nclips; i++)
        if (!strcmp(p->clip[i].src, src)) return p->clip[i].loaded ? i : -1;
    if (p->nclips >= UIP_CLIPS) return -1;
    UipClip *c = &p->clip[p->nclips++];
    memset(c, 0, sizeof *c);
    snprintf(c->src, sizeof c->src, "%s", src);
    c->game = -1;
    c->narr = (s8)game;
    char rel[160], path[1200];
    snprintf(rel, sizeof rel, "%s/sysaudio/names/%s.wav", kManifestGameKeys[game], fighter);
    FILE *f = sm_cache_path(path, sizeof path, rel) ? fopen(path, "rb") : NULL;
    if (!f) {   // (no extraction of it: silent, once)
        c->failed = true;
        if (!quiet) fprintf(stderr, "uisound: no name call for %s %s (tools: sysaudio writes <cache>/<game>/sysaudio/names/)\n", kManifestGameKeys[game], fighter);
        return -1;
    }
    fclose(f);
    decode(c, path);
    if (c->loaded) {
        f32 g = 1.0F;
        if (p->bal.normalize) {   // (the call brought to the narrator's level once, in its decoded copy)
            VnEvent ev = { c->data, c->pcm.frames, c->pcm.rate, c->pcm.channels, 0.0F, 1.0F, 1.0F };
            g = vn_gain(vn_measure(&ev, 1), VN_NARRATOR_LUFS, VN_NARRATOR_PEAK);
            au_clip_apply_gain(c->data, (size_t)c->pcm.frames * c->pcm.channels, g);
        }
        name_envelope(c);
        fprintf(stderr, "uisound: the name call %s %s (%.2f s, %+.1f dB)\n", kManifestGameKeys[game], fighter, (double)c->pcm.frames / c->pcm.rate,
                (double)(20.0F * log10f(g)));
    }
    return c->loaded ? (s32)(c - p->clip) : -1;
}

// The call of the fighter being played: its costume's own (names/<id>_c<NN>.wav, costname.h: Larry, Alph, the female
// Villager) where sysaudio wrote one, else the fighter's.
static s32 name_clip(UiPlayer *p, s32 game, const char *fighter)
{
    if (p->name_replaced) return -1;   // (a theme's narrator says it: uiplayer_set_name_replaced)
    if (p->call_costume >= 0 && fighter && fighter[0]) {
        char id[MANIFEST_ID_MAX + 8];
        snprintf(id, sizeof id, "%s_c%02d", fighter, (int)(p->call_costume > 99 ? 99 : p->call_costume));
        const s32 c = name_clip_file(p, game, id, true);
        if (c >= 0) return c;
    }
    return name_clip_file(p, game, fighter, false);
}

static UipGroup *group_of(UiPlayer *p, u32 id)
{
    for (s32 i = 0; id && i < UIP_GROUPS; i++)
        if (p->group[i].id == id) return &p->group[i];
    return NULL;
}

static void group_stop(UiPlayer *p, UipGroup *g, bool cancel)
{
    for (s32 k = 0; k < UIP_SLOTS; k++) {
        if (g->voice[k]) {
            AuMixer *m = g->fm[k] ? &p->fmix : &p->mix;
            if (cancel) au_voice_cancel(m, g->voice[k]);
            else au_voice_release(m, g->voice[k], CUT_FRAMES);
        }
        g->voice[k] = 0, g->wait_clip[k] = -1;
    }
}

// A name call through its narrator's effects, as its game runs them live on the select screen (the clips are dry):
// Brawl's AUX B (ReverbHi) and C (Delay) at the narrator's sends, no stage effect off a stage. Other games' narrators: none (dry as before).
static void narrator_fx(UiPlayer *p, s32 narr, u32 h)
{
    if (narr < 0 || narr >= MGAME_COUNT || !h) return;
    if (!p->aux_tried[narr]) {
        p->aux_tried[narr] = true;
        if (narr == MGAME_BRAWL) {
            AuAuxDesc bus[3];
            f32 send[3];
            brawl_audio_menu_fx(bus, send);
            for (s32 k = 0; k < 3; k++)
                if (bus[k].stage[0].kind) p->aux_brawl[k] = au_aux_acquire(&p->mix, &bus[k]);
        }
    }
    if (narr == MGAME_BRAWL) {
        AuAuxDesc bus[3];
        f32 send[3];
        brawl_audio_menu_fx(bus, send);
        for (u32 k = 0; k < 3; k++) au_voice_send(&p->mix, h, k, p->aux_brawl[k], send[k]);
    }
}

static u32 start_voice(UiPlayer *p, s32 c, f32 vol, f32 rate)
{
    AuVoiceDesc d = { &p->clip[c].pcm, vol > 2.0F ? 2.0F : vol, 0.5F, rate, AU_BUS_SFX, 1, -1, 0.0F, 0, 0, 0 };
    u32 h = au_voice_start(&p->mix, &d);
    if (p->clip[c].src[0] == 'n' && !strncmp(p->clip[c].src, "name:", 5)) {
        narrator_fx(p, p->clip[c].narr, h);
        for (s32 k = 0; h && k < UIP_NARR; k++)   // (the duck's sidechain: a free slot, else the last)
            if (!p->narr_voice[k] || !au_voice_alive(&p->mix, p->narr_voice[k]) || k == UIP_NARR - 1) {
                p->narr_voice[k] = h, p->narr_clip[k] = c;
                break;
            }
    }
    return h;
}

// A fighter's sound (a victory event, a pick) on the fighters' mixer: its level over the headroom (the mixer's output is
// brought back up in uiplayer_render_add), a send to the room.
static u32 start_fighter(UiPlayer *p, s32 c, f32 vol, f32 rate)
{
    f32 v = vol / UIPLAYER_HEADROOM;
    AuVoiceDesc d = { &p->clip[c].pcm, v > 1.0F ? 1.0F : v, 0.5F, rate, AU_BUS_SFX, 1, -1, 0.0F, 0, 0, 0 };
    u32 h = au_voice_start(&p->fmix, &d);
    if (h && p->room && p->bal.room) au_voice_send(&p->fmix, h, 0, p->room, UIPLAYER_ROOM_SEND);
    return h;
}

// Start a group's slot k now: a fighter's on fmix (g->fm[k], set by the caller), else on mix.
static void slot_start(UiPlayer *p, UipGroup *g, s32 k, s32 c, f32 vol, f32 rate)
{
    g->voice[k] = g->fm[k] ? start_fighter(p, c, vol, rate) : start_voice(p, c, vol, rate);
}

u32 uiplayer_play(UiPlayer *p, s32 action, s32 port) { AU_OWN(); return uiplayer_play_fighter(p, action, port, -1, NULL); }

// A free group slot (start_due frees the finished), else the oldest goes; all its sounds wait for nothing (-1).
static UipGroup *group_new(UiPlayer *p)
{
    UipGroup *g = NULL;
    for (s32 i = 0; i < UIP_GROUPS && !g; i++)
        if (!p->group[i].id) g = &p->group[i];
    if (!g) {
        g = &p->group[0];
        for (s32 i = 1; i < UIP_GROUPS; i++)
            if (p->group[i].id < g->id) g = &p->group[i];
        group_stop(p, g, false);
    }
    memset(g, 0, sizeof *g);
    g->id = ++p->next_id ? p->next_id : ++p->next_id;
    g->port = -1;
    for (s32 k = 0; k < UIP_SLOTS; k++) g->wait_clip[k] = -1;
    return g;
}

// --- the select sounds (selpicks.h) ----------------------------------------------------------------------------------

// A pick's clip ("<game>:<name>"): a file in the cache's picks/, pending extraction (uiplayer_poll) while there is none.
static s32 pick_clip(UiPlayer *p, const char *id)
{
    const char *colon = strchr(id, ':');
    s32 game = -1;
    if (colon && colon - id < 16) {
        char g[16];
        memcpy(g, id, (size_t)(colon - id)), g[colon - id] = 0;
        game = selpicks_game(g);
    }
    if (game < 0) return -1;
    char src[sizeof p->clip[0].src];
    snprintf(src, sizeof src, "pick:%s", id);
    for (s32 i = 0; i < p->nclips; i++)
        if (p->clip[i].pick && !strcmp(p->clip[i].src, src)) return i;
    if (p->nclips >= UIP_CLIPS) return -1;
    UipClip *c = &p->clip[p->nclips];
    memset(c, 0, sizeof *c);
    snprintf(c->src, sizeof c->src, "%s", src);
    snprintf(c->pname, sizeof c->pname, "%s", colon + 1);
    c->game = -1;
    c->narr = -1;
    c->pick = true;
    c->pgame = (u8)game;
    char path[1400];
    if (!selpicksx_path(game, c->pname, path, sizeof path)) c->failed = true;
    else {
        FILE *f = fopen(path, "rb");
        if (f) fclose(f), decode(c, path);
        else if (selpicksx_failed(game, c->pname)) c->failed = true;   // (tried before: stays out)
    }
    return p->nclips++;
}

// Make every pick's clip (loaded now what the cache has; the rest wait for uiplayer_poll's extraction).
static void picks_bind(UiPlayer *p)
{
    p->ptried = 0;
    for (s32 i = 0; i < p->picks.n; i++) {
        const SelPickSet *s = &p->picks.set[i];
        s32 g = selpicks_game(s->game);
        for (s32 k = 0; k < s->n; k++) {
            if (!strcmp(s->pick[k].id, "name")) name_clip(p, g, s->fighter);
            else pick_clip(p, s->pick[k].id);
        }
    }
    count(p);
}

void uiplayer_set_picks(UiPlayer *p, const SelPicks *t)
{
    AU_OWN();
    if (!p) return;
    selpicks_free(&p->picks);
    selpicks_copy(&p->picks, t);
    picks_bind(p);
}

void uiplayer_load_picks(UiPlayer *p, const char *data_dir, const char *user_dir)
{
    AU_OWN();
    if (!p) return;
    SelPicks t;
    selpicks_init(&t);
    char path[1400], err[200];
    const char *files[2][2] = { { data_dir, "css/select_sounds.toml" }, { user_dir, "select_sounds.toml" } };
    bool logged = false;
    for (s32 i = 0; i < 2; i++) {
        if (!files[i][0] || !files[i][0][0]) continue;
        snprintf(path, sizeof path, "%s/%s", files[i][0], files[i][1]);
        int r = selpicks_load(&t, path, err, sizeof err);
        if (r > 0 && !logged && err[0]) fprintf(stderr, "uisound: %s: %s (that entry skipped)\n", path, err), logged = true;
        else if (r < 0) fprintf(stderr, "uisound: %s: %s (not used)\n", path, err);
        else if (r > 0) fprintf(stderr, "uisound: %s\n", path);
    }
    uiplayer_set_picks(p, &t);
    if (t.n) fprintf(stderr, "uisound: select sounds for %d fighters\n", (int)t.n);
    fprintf(stderr, "uisound: a locked fighter plays %s\n", t.source == SELP_SOURCE_PICKS ? "its picks (source = \"picks\")" :
            "its select motion's own sounds where they were extracted, else its picks (source = \"victory\")");
    selpicks_free(&t);
    uiplayer_load_victory(p);
}

void uiplayer_load_victory(UiPlayer *p)
{
    AU_OWN();
    if (!p) return;
    for (s32 g = 0; g < MGAME_COUNT; g++) {
        char ip[1200];
        s32 r = victoryx_index_path(g, ip, sizeof ip) ? vic_load(&p->vic, g, ip) : 0;
        p->vic_state[g] = (s8)(r > 0 ? 1 : -1);
        if (r > 0 && p->norm_state[g] != 2) p->norm_state[g] = 1;
        if (r > 0) {
            s32 n = 0;
            for (s32 i = 0; i < p->vic.n; i++) n += p->vic.set[i].game == g && p->vic.set[i].n > 0;
            fprintf(stderr, "uisound: %s's victory sounds: %d motions with sounds (%s)\n", kManifestGameKeys[g], (int)n, ip);
        } else if (r < 0) fprintf(stderr, "uisound: %s: stale or unreadable: extracted again when %s is open\n", ip, kManifestGameKeys[g]);
    }
}

void uiplayer_set_motion_fn(UiPlayer *p, UiPlayerMotionFn fn, void *user)
{
    AU_OWN();
    if (p) p->motion_fn = fn, p->motion_user = user;
}

f32 uiplayer_select_delay(const UiPlayer *p, s32 port) { return p && port >= 0 && port < 8 ? p->sel_delay[port] : 0.0F; }

bool uiplayer_victory_after_call(const UiPlayer *p) { return p && p->picks.start == SELP_START_AFTER_CALL; }

const VicTable *uiplayer_victory(const UiPlayer *p) { AU_OWN(); return p ? &p->vic : NULL; }

const SelPicks *uiplayer_picks(const UiPlayer *p) { AU_OWN(); return p ? &p->picks : NULL; }

// The picks of a fighter locked in: every sound on its own voice, started `at` seconds on. 0 if the fighter has none
// that can sound (then the action's own layers play).
static u32 play_picks(UiPlayer *p, s32 port, s32 game, const char *fighter)
{
    const SelPickSet *set = game >= 0 && game < MGAME_COUNT && fighter ? selpicks_find(&p->picks, kManifestGameKeys[game], fighter) : NULL;
    if (!set) return 0;
    s32 clip[SELP_MAX];
    bool any = false;
    for (s32 k = 0; k < set->n; k++) {
        bool name = !strcmp(set->pick[k].id, "name");
        clip[k] = name ? -1 : pick_clip(p, set->pick[k].id);   // (the name call is always the first sound: below)
        if (clip[k] >= 0 && !p->clip[clip[k]].loaded) clip[k] = -1;
        any |= clip[k] >= 0 || name;   // (a fighter that picked only the call: the call alone)
    }
    if (!any) return 0;
    if (port >= 0 && port < 8) {   // the player's last picks cut short (a new lock-in)
        UipGroup *old = group_of(p, p->last_pick[port]);
        if (old) group_stop(p, old, false), old->id = 0;
    }
    UipGroup *g = group_new(p);
    g->action = UISND_CSS_SELECT;
    g->port = port;
    const s32 nc = name_clip(p, game, fighter);   // the announcer's call of the fighter: always, at once
    f32 delay = 0.0F;                             // the picks start when it ends (none: at once)
    if (nc >= 0 && p->clip[nc].loaded) {
        g->voice[set->n] = start_voice(p, nc, p->map.volume, 1.0F);
        delay = (f32)p->clip[nc].pcm.frames / (f32)p->clip[nc].pcm.rate + UIPLAYER_PICK_GAP;
    } else if (p->name_replaced) delay = p->name_replaced_s + UIPLAYER_PICK_GAP;
    bool sounds = g->voice[set->n] != 0;
    f32 norm = 1.0F;
    if (p->bal.normalize) {   // (the picks' level: measured at their first play, once a run)
        const VnRow *r = vn_find(&p->norm, game, fighter, "picks");
        if (!r) {
            VnEvent ev[SELP_MAX];
            s32 n = 0;
            for (s32 k = 0; k < set->n; k++)
                if (clip[k] >= 0) {
                    const AuPcm *c = &p->clip[clip[k]].pcm;
                    ev[n++] = (VnEvent){ c->data, c->frames, c->rate, c->channels, set->pick[k].at, set->pick[k].gain,
                                         powf(2.0F, set->pick[k].pitch / 12.0F) };
                }
            vn_put(&p->norm, game, fighter, "picks", vn_measure(ev, n));
            r = vn_find(&p->norm, game, fighter, "picks");
        }
        if (r) norm = vn_gain(r->lv, VN_FIGHTER_LUFS, VN_PEAK_CEILING);
    }
    for (s32 k = 0; k < set->n; k++) {
        if (clip[k] < 0) continue;
        sounds = true;
        f32 vol = set->pick[k].gain * norm * p->map.volume, rate = powf(2.0F, set->pick[k].pitch / 12.0F);
        u64 at = (u64)((set->pick[k].at + delay) * (f32)AU_RATE);
        g->fm[k] = 1;
        if (at == 0) slot_start(p, g, k, clip[k], vol, rate);
        else g->wait_clip[k] = clip[k], g->wait_at[k] = p->frames + at, g->wait_vol[k] = vol, g->wait_rate[k] = rate;
    }
    if (!sounds) {   // (only the call was picked and it can't sound: the action's layers play)
        g->id = 0;
        return 0;
    }
    if (port >= 0 && port < 8) p->last_pick[port] = g->id;
    p->st.played[UISND_CSS_SELECT]++;
    return g->id;
}

// A victory clip ("<fighter>/<n>.wav" under the game's victory/): a clip, decoded now (the first play), -1 none.
static s32 vic_clip(UiPlayer *p, s32 game, const char *rel)
{
    char src[sizeof p->clip[0].src];
    snprintf(src, sizeof src, "vic:%s:%s", kManifestGameKeys[game], rel);
    for (s32 i = 0; i < p->nclips; i++)
        if (p->clip[i].vic && !strcmp(p->clip[i].src, src)) return p->clip[i].loaded ? i : -1;
    if (p->nclips >= UIP_CLIPS) return -1;
    UipClip *c = &p->clip[p->nclips++];
    memset(c, 0, sizeof *c);
    snprintf(c->src, sizeof c->src, "%s", src);
    c->game = -1;
    c->narr = -1;
    c->vic = true;
    char dir[1100], path[1400];
    if (!victoryx_dir(game, dir, sizeof dir)) {
        c->failed = true;
        return -1;
    }
    snprintf(path, sizeof path, "%s/%s", dir, rel);
    decode(c, path);
    return c->loaded ? (s32)(c - p->clip) : -1;
}

// One of an event's clips ("a|b|c": the game's random choice, ours from the player's own roll).
static s32 vic_pick(UiPlayer *p, s32 game, const char *clips)
{
    char alt[VIC_ALTS][VIC_CLIP_MAX];
    s32 n = 0;
    for (const char *c = clips; *c && n < VIC_ALTS;) {
        const char *bar = strchr(c, '|');
        size_t l = bar ? (size_t)(bar - c) : strlen(c);
        if (l && l < VIC_CLIP_MAX) memcpy(alt[n], c, l), alt[n][l] = 0, n++;
        c += l + (bar ? 1 : 0);
    }
    if (!n) return -1;
    p->rng = p->rng * 1664525u + 1013904223u;
    s32 k = (s32)((p->rng >> 8) % (u32)n);
    for (s32 t = 0; t < n; t++) {   // (a choice that doesn't load: the next)
        s32 c = vic_clip(p, game, alt[(k + t) % n]);
        if (c >= 0) return c;
    }
    return -1;
}

// A victory set's normalising gain (vicnorm.h): its game's table (the cache's, read by the worker), else the set measured
// now from the clips this play chose (once a run: remembered in the table).
static f32 vic_norm(UiPlayer *p, s32 game, const VicSet *set, const s32 *clip)
{
    const VnRow *r = vn_find(&p->norm, game, set->fighter, set->motion);
    if (!r) {
        VnEvent ev[VIC_SET_MAX];
        s32 n = 0;
        for (s32 k = 0; k < set->n && k < VIC_SET_MAX; k++)
            if (clip[k] >= 0) {
                const VicSound *e = &p->vic.ev[set->first + k];
                const AuPcm *c = &p->clip[clip[k]].pcm;
                ev[n++] = (VnEvent){ c->data, c->frames, c->rate, c->channels, e->at, e->gain, powf(2.0F, e->pitch / 12.0F) };
            }
        vn_put(&p->norm, game, set->fighter, set->motion, vn_measure(ev, n));
        r = vn_find(&p->norm, game, set->fighter, set->motion);
    }
    return r ? vn_gain(r->lv, VN_FIGHTER_LUFS, VN_PEAK_CEILING) : 1.0F;
}

// A locked fighter's select motion's own sounds (victory.h), each at its time in the motion: the announcer's call at
// once, the motion's timeline from the lock-in too (victory_start = "after_call": from the call's end + the gap). 0 if the
// fighter has none that can sound (then its picks, then the layers).
static u32 play_victory(UiPlayer *p, s32 port, s32 game, const char *fighter)
{
    if (p->picks.source == SELP_SOURCE_PICKS || game < 0 || game >= MGAME_COUNT || !fighter || !fighter[0] || p->vic_state[game] <= 0) return 0;
    char motion[48] = "";
    if (p->motion_fn && !p->motion_fn(p->motion_user, port, game, fighter, motion, sizeof motion)) motion[0] = 0;
    const VicSet *set = vic_find_costume(&p->vic, game, fighter, p->call_costume, motion);   // (its costume's voice: Smash 4, Ultimate)
    if (!set || !set->n) return 0;
    s32 clip[VIC_SET_MAX];
    bool any = false;
    for (s32 k = 0; k < set->n && k < VIC_SET_MAX; k++) any |= (clip[k] = vic_pick(p, game, p->vic.ev[set->first + k].clip)) >= 0;
    if (!any) return 0;
    if (port >= 0 && port < 8) {   // the player's last lock-in's sounds cut short
        UipGroup *old = group_of(p, p->last_pick[port]);
        if (old) group_stop(p, old, false), old->id = 0;
    }
    UipGroup *g = group_new(p);
    g->action = UISND_CSS_SELECT;
    g->port = port;
    const s32 nc = name_clip(p, game, fighter);
    f32 shift = 0.0F;
    if (nc >= 0 && p->clip[nc].loaded) {
        g->voice[0] = start_voice(p, nc, p->map.volume, 1.0F);
        if (p->picks.start == SELP_START_AFTER_CALL) shift = (f32)p->clip[nc].pcm.frames / (f32)p->clip[nc].pcm.rate + UIPLAYER_PICK_GAP;
    } else if (p->name_replaced && p->picks.start == SELP_START_AFTER_CALL) shift = p->name_replaced_s + UIPLAYER_PICK_GAP;
    const f32 norm = p->bal.normalize ? vic_norm(p, game, set, clip) : 1.0F;
    for (s32 k = 0; k < set->n && k < VIC_SET_MAX; k++) {
        if (clip[k] < 0) continue;
        const VicSound *e = &p->vic.ev[set->first + k];
        f32 vol = e->gain * norm * p->map.volume, rate = powf(2.0F, e->pitch / 12.0F);
        u64 at = (u64)((e->at + shift) * (f32)AU_RATE);
        g->fm[k + 1] = 1;
        if (at == 0) slot_start(p, g, k + 1, clip[k], vol, rate);
        else g->wait_clip[k + 1] = clip[k], g->wait_at[k + 1] = p->frames + at, g->wait_vol[k + 1] = vol, g->wait_rate[k + 1] = rate;
    }
    if (port >= 0 && port < 8) p->last_pick[port] = g->id, p->sel_delay[port] = shift;
    p->st.played[UISND_CSS_SELECT]++;
    p->st.victory++;
    fprintf(stderr, "uisound: P%d %s %s: %s's %d sounds (asked \"%s\"), from %.2f s, at %+.1f dB\n", (int)port + 1, kManifestGameKeys[game], set->fighter,
            set->motion, (int)set->n, motion, (double)shift, (double)(20.0F * log10f(norm)));
    return g->id;
}

// A player's pending picks stop (-1: everyone's): the lock was undone, or the screen moved on.
static void picks_cancel(UiPlayer *p, s32 port)
{
    for (s32 i = 0; i < UIP_GROUPS; i++) {
        UipGroup *g = &p->group[i];
        if (!g->id || g->port < 0 || (port >= 0 && g->port != port)) continue;
        group_stop(p, g, false);
        g->id = 0;
    }
    for (s32 k = 0; k < 8; k++)
        if (port < 0 || k == port) p->sel_delay[k] = 0.0F;
}

u32 uiplayer_play_fighter(UiPlayer *p, s32 action, s32 port, s32 game, const char *fighter)
{
    AU_OWN();
    if (!p || action < 0 || action >= UISND_COUNT) return 0;
    if (p->map.local_only && port >= 0 && port < 8 && !((p->local >> port) & 1u)) return 0;
    if (p->picks.n || p->vic.n) {
        if (action == UISND_BACK && port >= 0) picks_cancel(p, port);   // unlocked or left
        else if (action == UISND_CONFIRM || action == UISND_STAGE_MOVE || action == UISND_STAGE_SELECT || action == UISND_STAGE_PICK)
            picks_cancel(p, -1);                                         // the character select is over
        else if (action == UISND_CSS_SELECT) {
            if (port >= 0 && port < 8) p->sel_delay[port] = 0.0F;
            u32 h = play_victory(p, port, game, fighter);   // (source "victory": the motion's own; "picks": none)
            if (!h) h = play_picks(p, port, game, fighter);
            if (h) return h;
        }
    }
    s32 a = action;
    if (resolve(p, action, &a) == -1) {
        p->st.silent++;
        return 0;
    }
    // the action's last play cut short (one at a time per action, as the games' menus have a track each)
    UipGroup *old = group_of(p, p->last[action]);
    if (old) group_stop(p, old, false), old->id = 0;
    UipGroup *g = group_new(p);
    g->action = a;
    bool any = false;
    for (s32 k = 0; k < p->nlay[a]; k++) {
        s32 c = p->lay[a][k] == UIP_NAME ? name_clip(p, game, fighter) : p->lay[a][k];
        if (c < 0 || !p->clip[c].loaded) continue;
        f32 vol = p->lay_vol[a][k] * p->map.volume;
        u64 at = (u64)(p->lay_delay[a][k] * (f32)AU_RATE);
        if (at == 0) {
            slot_start(p, g, k, c, vol, 1.0F);
            any |= g->voice[k] != 0;
        } else {
            g->wait_clip[k] = c, g->wait_at[k] = p->frames + at, g->wait_vol[k] = vol, g->wait_rate[k] = 1.0F;
            any = true;
        }
    }
    if (!any) {
        g->id = 0;
        p->st.silent++;
        return 0;
    }
    p->last[action] = g->id;
    p->st.played[a]++;
    return g->id;
}

// Game gm's own pause / unpause clips (the first catalogued candidate of each), once the game is open: a missing one is then
// extracted by uiplayer_poll like the map's.
static void own_bind(UiPlayer *p)
{
    for (s32 gm = 0; gm < MGAME_COUNT; gm++) {
        if (p->own[0][gm] != UIP_OWN_UNBOUND || !gamedata_is_open(gm)) continue;
        for (s32 i = 0; i < 2; i++) {
            p->own[i][gm] = -1;
            const s32 act = i ? UISND_UNPAUSE : UISND_PAUSE;
            for (u32 k = 0; k < kUiSndCatalogCount && p->own[i][gm] < 0; k++)
                if (kUiSndCatalog[k].game == gm && kUiSndCatalog[k].action == act) {
                    char ref[UISND_REF_MAX];
                    snprintf(ref, sizeof ref, "%s:%s", kManifestGameKeys[gm], kUiSndCatalog[k].name);
                    p->own[i][gm] = clip_for(p, ref, "");
                }
        }
        count(p);
    }
}

u32 uiplayer_play_own(UiPlayer *p, s32 action, s32 port, s32 game)
{
    AU_OWN();
    if (!p || (action != UISND_PAUSE && action != UISND_UNPAUSE)) return uiplayer_play(p, action, port);
    if (p->map.e[action].set || p->silenced[action]) return uiplayer_play(p, action, port);   // (the map's own choice)
    if (p->map.local_only && port >= 0 && port < 8 && !((p->local >> port) & 1u)) return 0;
    const s32 c = game >= 0 && game < MGAME_COUNT ? p->own[action == UISND_UNPAUSE][game] : -1;
    if (c < 0 || c >= p->nclips || !p->clip[c].loaded) {
        p->st.silent++;
        return 0;
    }
    UipGroup *old = group_of(p, p->last[action]);
    if (old) group_stop(p, old, false), old->id = 0;
    UipGroup *g = group_new(p);
    g->action = action;
    static f32 own_gain;
    if (own_gain == 0.0F) own_gain = powf(10.0F, UIPLAYER_OWN_PAUSE_DB / 20.0F);
    slot_start(p, g, 0, c, p->map.volume * own_gain, 1.0F);
    if (!g->voice[0]) {
        g->id = 0;
        p->st.silent++;
        return 0;
    }
    p->last[action] = g->id;
    p->st.played[action]++;
    return g->id;
}

bool uiplayer_port_local(const UiPlayer *p, s32 port)
{
    AU_OWN();
    return !p || !p->map.local_only || port < 0 || port >= 8 || ((p->local >> port) & 1u);
}

void uiplayer_set_name_replaced(UiPlayer *p, bool on, f32 seconds)
{
    AU_OWN();
    if (p) p->name_replaced = on, p->name_replaced_s = on && seconds > 0.0F ? seconds : 0.0F;
}

u32 uiplayer_play_fighter_costume(UiPlayer *p, s32 action, s32 port, s32 game, const char *fighter, s32 costume)
{
    AU_OWN();
    if (!p) return 0;
    p->call_costume = costume;
    const u32 h = uiplayer_play_fighter(p, action, port, game, fighter);
    p->call_costume = -1;
    return h;
}

void uiplayer_cancel(UiPlayer *p, u32 handle)
{
    AU_OWN();
    UipGroup *g = p ? group_of(p, handle) : NULL;
    if (!g) return;
    bool alive = false;
    for (s32 k = 0; k < UIP_SLOTS; k++) alive |= (g->voice[k] && au_voice_alive(g->fm[k] ? &p->fmix : &p->mix, g->voice[k])) || g->wait_clip[k] >= 0;
    if (alive) p->st.cancelled++;
    if (g->port >= 0 && g->port < 8 && p->last_pick[g->port] == g->id) p->sel_delay[g->port] = 0.0F;
    group_stop(p, g, true);
    g->id = 0;
}

// The delayed layers whose time has come (before each chunk the mixer renders).
static void start_due(UiPlayer *p)
{
    for (s32 i = 0; i < UIP_GROUPS; i++) {
        UipGroup *g = &p->group[i];
        if (!g->id) continue;
        bool live = false;
        for (s32 k = 0; k < UIP_SLOTS; k++) {
            if (g->wait_clip[k] >= 0 && p->frames >= g->wait_at[k]) {
                slot_start(p, g, k, g->wait_clip[k], g->wait_vol[k], g->wait_rate[k]);
                g->wait_clip[k] = -1;
            }
            live |= g->wait_clip[k] >= 0 || (g->voice[k] && au_voice_alive(g->fm[k] ? &p->fmix : &p->mix, g->voice[k]));
        }
        if (!live) g->id = 0;   // (done: the slot is free)
    }
}

// --- the extraction of what the cache lacks --------------------------------------------------------------

// The select sounds' clips the cache lacks, of one game (the first that is open): extracted from its data, then loaded.
// True if it took this call (an extraction is a short hitch the first time only: one game per call).
static bool picks_poll(UiPlayer *p)
{
    for (s32 g = 0; g < MGAME_COUNT; g++) {
        if (p->ptried >> g & 1u) continue;
        const char *names[64];
        s32 idx[64];
        u32 n = 0;
        for (s32 i = 0; i < p->nclips && n < 64; i++) {
            const UipClip *c = &p->clip[i];
            if (c->pick && c->pgame == g && !c->loaded && !c->failed) names[n] = c->pname, idx[n++] = i;
        }
        if (!n) continue;
        if (!gamedata_is_open(g)) continue;
        if (!sm_trylock(fsession_sm_game(g))) return true;   // (an importer job holds the game: next frame)
        p->ptried |= 1u << g;
        u32 w = selpicksx_extract(g, names, n, stderr);
        sm_unlock(fsession_sm_game(g));
        fprintf(stderr, "uisound: %s's select sounds extracted into the cache: %u of %u clips\n", kManifestGameKeys[g], w, n);
        for (u32 k = 0; k < n; k++) {
            UipClip *c = &p->clip[idx[k]];
            char path[1400];
            if (selpicksx_path(g, c->pname, path, sizeof path)) {
                FILE *f = fopen(path, "rb");
                if (f) fclose(f), decode(c, path);
                else c->failed = true;
            } else c->failed = true;
        }
        count(p);
        return true;
    }
    return false;
}

typedef struct VicJob {
    UiPlayer *p;
    s32 game;
} VicJob;

static void *vic_worker(void *u)
{
    VicJob *j = u;
    s32 r = victoryx_extract_game(j->game, NULL, stderr);
    j->p->vic_done = r + 2;   // (read by uiplayer_poll on the main thread)
    free(j);
    return NULL;
}

// The victory sounds' extraction: a game whose index is missing or stale, once it is open, on a worker thread (the game's
// lock per fighter); its index read when it is done. True while one runs or one started.
static bool vic_poll(UiPlayer *p)
{
    if (p->vic_busy >= 0) {
        if (!p->vic_done) return true;
        pthread_join(p->vic_th, NULL);
        const s32 g = p->vic_busy, r = p->vic_done - 2;
        p->vic_busy = -1, p->vic_done = 0;
        char ip[1200];
        s32 ok = r >= 0 && victoryx_index_path(g, ip, sizeof ip) ? vic_load(&p->vic, g, ip) : -1;
        p->vic_state[g] = (s8)(ok > 0 ? 1 : -1);
        if (ok > 0) p->norm_state[g] = 1;   // (a new extraction: its table again)
        if (ok > 0) fprintf(stderr, "uisound: %s's victory sounds extracted into the cache: %d fighters with sounds\n", kManifestGameKeys[g], (int)r);
        else fprintf(stderr, "uisound: %s's victory sounds can't be extracted (its fighters keep their picks)\n", kManifestGameKeys[g]);
        return false;
    }
    if (p->picks.source == SELP_SOURCE_PICKS) return false;
    for (s32 g = 0; g < MGAME_COUNT; g++) {
        if (p->vic_state[g] >= 0 || (p->vic_tried >> g & 1u) || !gamedata_is_open(g)) continue;
        p->vic_tried |= 1u << g;
        VicJob *j = malloc(sizeof *j);
        if (!j) return false;
        j->p = p, j->game = g;
        p->vic_done = 0;
        if (pthread_create(&p->vic_th, NULL, vic_worker, j)) {
            free(j);
            fprintf(stderr, "uisound: %s's victory sounds: no worker thread\n", kManifestGameKeys[g]);
            return false;
        }
        p->vic_busy = g;
        fprintf(stderr, "uisound: %s's victory sounds aren't in the cache: extracting them (a worker thread)\n", kManifestGameKeys[g]);
        return true;
    }
    return false;
}

typedef struct NormJob {
    UiPlayer *p;
    s32 game;
} NormJob;

static void *norm_worker(void *u)
{
    NormJob *j = u;
    bool hit = false;
    s32 r = vn_level_game(j->game, &j->p->norm_out, &hit, stderr);
    if (r >= 0) fprintf(stderr, "uisound: %s's victory sets' levels: %d (%s)\n", kManifestGameKeys[j->game], (int)r, hit ? "the cache's" : "measured, cached");
    j->p->norm_done = r + 2;   // (read by uiplayer_poll on the main thread)
    free(j);
    return NULL;
}

// The fighters' levels (vicnorm.h): each game whose victory index was read gets its table, the cache's or measured, on a
// worker thread (one game at a time); merged when it is done.
static void norm_poll(UiPlayer *p)
{
    if (p->norm_busy >= 0) {
        if (!p->norm_done) return;
        pthread_join(p->norm_th, NULL);
        const s32 g = p->norm_busy;
        if (p->norm_done >= 2) vn_merge(&p->norm, &p->norm_out, g);
        p->norm_state[g] = 2;
        p->norm_busy = -1, p->norm_done = 0;
        vn_free(&p->norm_out);
        return;
    }
    if (!p->bal.normalize) return;
    for (s32 g = 0; g < MGAME_COUNT; g++) {
        if (p->norm_state[g] != 1) continue;
        NormJob *j = malloc(sizeof *j);
        if (!j) return;
        j->p = p, j->game = g;
        p->norm_done = 0;
        vn_init(&p->norm_out);
        if (pthread_create(&p->norm_th, NULL, norm_worker, j)) {
            free(j);
            p->norm_state[g] = 2;   // (no thread: its sets are measured as they play)
            return;
        }
        p->norm_busy = g;
        return;
    }
}

void uiplayer_poll(UiPlayer *p, bool idle)
{
    AU_OWN();
    if (!p) return;
    norm_poll(p);
    victoryx_pause(!idle);   // (a running extraction holds before its next fighter through a match's loading and the match)
    if (p->vic_busy >= 0 || idle) vic_poll(p);   // (a running one is collected even in a match)
    own_bind(p);   // (the open games' pause sounds: read from the cache at once, a missing one extracted below when idle)
    if (!idle) return;
    if (p->st.missing && picks_poll(p)) return;
    if (!p->st.missing) return;
    for (s32 i = 0; i < p->nclips; i++) {
        UipClip *c = &p->clip[i];
        if (c->loaded || c->failed || c->game < 0 || (p->tried >> c->game & 1u)) continue;
        if (!gamedata_is_open(c->game)) continue;
        if (!uisndx_find(c->game, c->name)) {   // not catalogued: only the cache can have it
            p->tried |= 1u << c->game;
            fprintf(stderr, "uisound: %s isn't extracted (sysaudio writes the games' sound banks into the cache)\n", c->src);
            continue;
        }
        if (!sm_trylock(fsession_sm_game(c->game))) return;   // (an importer job holds the game: next frame)
        p->tried |= 1u << c->game;
        char rel[64], dir[1024];
        snprintf(rel, sizeof rel, "%s/sysaudio", kManifestGameKeys[c->game]);
        u32 n = sm_cache_path(dir, sizeof dir, rel) ? uisndx_extract_game(c->game, dir, stderr) : 0;
        sm_unlock(fsession_sm_game(c->game));
        p->st.extracted++;
        fprintf(stderr, "uisound: %s's menu sounds extracted into the cache: %u clips\n", kManifestGameKeys[c->game], n);
        for (s32 j = 0; j < p->nclips; j++)
            if (p->clip[j].game == c->game) clip_load(&p->clip[j]);
        count(p);
        return;   // (one game per frame)
    }
}

// --- output ----------------------------------------------------------------------------------------------

void uiplayer_volumes(UiPlayer *p, f32 master, f32 sfx)
{
    AU_OWN();
    if (!p) return;
    p->mix.master = p->fmix.master = master;
    p->mix.bus_vol[AU_BUS_SFX] = p->fmix.bus_vol[AU_BUS_SFX] = sfx;
}

void uiplayer_set_balance(UiPlayer *p, UiPlayerBalance b)
{
    AU_OWN();
    if (!p) return;
    p->bal = b;
    if (!b.duck) p->duck = 1.0F, p->duck_hold = 0;
}

f32 uiplayer_duck_gain(const UiPlayer *p) { AU_OWN(); return p ? p->duck : 1.0F; }

// Is a narrator call heard now? Each call sounding: its clip's level at the voice's place, x its level.
static bool narrator_heard(UiPlayer *p)
{
    static f32 gate;
    if (gate == 0.0F) gate = powf(10.0F, UIPLAYER_DUCK_GATE_DB / 20.0F);
    bool heard = false;
    for (s32 k = 0; k < UIP_NARR; k++) {
        if (!p->narr_voice[k]) continue;
        AuVoice *v = au_voice_get(&p->mix, p->narr_voice[k]);
        const UipClip *c = p->narr_clip[k] >= 0 && p->narr_clip[k] < p->nclips ? &p->clip[p->narr_clip[k]] : NULL;
        if (!v || !c || !c->envl) {
            p->narr_voice[k] = 0;
            continue;
        }
        u32 w = (u32)(v->pos / (f64)c->env_hop);
        if (w < c->env_n && c->envl[w] * v->vol * v->env > gate) heard = true;
    }
    return heard;
}

// The menus' mixer, and the fighters' brought back up from the headroom and through the duck: a one-pole gain toward its
// target (down while a call is heard and its hold after, up otherwise), per frame.
void uiplayer_render_add(UiPlayer *p, f32 *out, u32 frames) { AU_OWN(); uiplayer_render_parts(p, out, NULL, frames); }

void uiplayer_render_parts(UiPlayer *p, f32 *out, f32 *fighters, u32 frames)
{
    AU_OWN();
    if (!p) return;
    static f32 att, rel, down;
    if (att == 0.0F) {
        att = 1.0F - expf(-1.0F / (UIPLAYER_DUCK_ATTACK * (f32)AU_RATE));
        rel = 1.0F - expf(-1.0F / (UIPLAYER_DUCK_RELEASE * (f32)AU_RATE));
        down = powf(10.0F, -UIPLAYER_DUCK_DB / 20.0F);
    }
    f32 buf[2 * UIP_CHUNK], fbuf[2 * UIP_CHUNK];
    for (u32 done = 0; done < frames;) {
        u32 n = frames - done < UIP_CHUNK ? frames - done : UIP_CHUNK;
        start_due(p);
        au_mix_render(&p->mix, buf, n);
        au_mix_render(&p->fmix, fbuf, n);
        f32 to = 1.0F;
        if (p->bal.duck) {
            if (narrator_heard(p)) p->duck_hold = (u32)(UIPLAYER_DUCK_HOLD * (f32)AU_RATE);
            if (p->duck_hold) to = down, p->duck_hold = p->duck_hold > n ? p->duck_hold - n : 0;
        }
        p->frames += n;
        for (u32 i = 0; i < n; i++) {
            p->duck += (to - p->duck) * (to < p->duck ? att : rel);
            const f32 g = UIPLAYER_HEADROOM * p->duck;
            for (u32 c = 0; c < 2; c++) {
                const size_t at = 2 * (done + i) + c;
                f32 v = out[at] + buf[2 * i + c], w = fbuf[2 * i + c] * g;
                if (fighters) {
                    w += fighters[at];
                    fighters[at] = w > AU_OUT_CEILING ? AU_OUT_CEILING : w < -AU_OUT_CEILING ? -AU_OUT_CEILING : w;
                } else v += w;
                out[at] = v > AU_OUT_CEILING ? AU_OUT_CEILING : v < -AU_OUT_CEILING ? -AU_OUT_CEILING : v;
            }
        }
        done += n;
    }
}

UiPlayerStatus uiplayer_status(const UiPlayer *p)
{
    AU_OWN();
    UiPlayerStatus s;
    memset(&s, 0, sizeof s);
    return p ? p->st : s;
}
