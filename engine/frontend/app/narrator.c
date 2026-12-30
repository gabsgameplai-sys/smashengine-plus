// narrator.c — see narrator.h.
#include "narrator.h"
#include "au_own.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "au_clip.h"
#include "sm_path.h"

#define NAR_NAMES 160       // fighters' names kept (the roster's 107 and then some)
#define NAR_TRACK 12        // the voices it can cut again
#define NAR_TARGET_DB (AU_CLIP_TARGET_DB + 4.0F)   // a voice reads over the music and the gunfire: 4 dB over what the themes' clips are levelled to

typedef struct NarClip {
    s16 *d;
    AuPcm pcm;
} NarClip;

typedef struct NarName {
    char id[48];
    NarClip c;   // c.d NULL: asked for and not there
} NarName;

struct Narrator {
    AuMixer *mix;
    char voice[64];
    char dir[1024];
    NarClip lead;                    // lead.wav
    NarClip call[SM_CALL_COUNT];     // calls/<call>.wav (winner_is falls back to the lead)
    NarName name[NAR_NAMES];
    s32 nnames;
    u32 track[NAR_TRACK];            // the voices started, to cut them again
    u32 lead_voice;
    bool lead_started;
    u32 ev_voice[FX_MAX];            // by fx slot: the voice an event started
    bool ev_took[FX_MAX];            // the slot's event was the narrator's
};

// Per call, dB over the voice's level: "Go" needs energy.
static f32 call_gain_db(SmCall c) { return c == SM_CALL_GO ? 3.0F : 0.0F; }

static bool load(const char *path, f32 extra_db, NarClip *out)
{
    size_t n = 0;
    void *b = SDL_LoadFile(path, &n);
    if (!b) return false;
    u32 frames = 0, ch = 0, rate = 0;
    s16 *d = au_clip_decode(b, n, &frames, &ch, &rate);
    SDL_free(b);
    if (!d) return false;
    f32 peak = 0;
    const f32 ld = au_clip_loudness(d, frames, ch, rate, &peak);
    au_clip_apply_gain(d, (size_t)frames * ch, au_clip_norm_gain(ld, peak, NAR_TARGET_DB + extra_db, AU_CLIP_PEAK_CEILING));
    out->d = d;
    out->pcm = (AuPcm){ d, frames, rate, (u8)ch, 0, 0 };
    return true;
}

static void clip_free(NarClip *c)
{
    free(c->d);
    memset(c, 0, sizeof *c);
}

Narrator *narrator_create(AuMixer *mix)
{
    AU_OWN();
    Narrator *n = calloc(1, sizeof *n);
    if (n) n->mix = mix;
    return n;
}

void narrator_stop(Narrator *n)
{
    AU_OWN();
    if (!n || !n->mix) return;
    for (s32 i = 0; i < NAR_TRACK; i++)
        if (n->track[i]) au_voice_cancel(n->mix, n->track[i]), n->track[i] = 0;
    n->lead_voice = 0, n->lead_started = false;
    memset(n->ev_voice, 0, sizeof n->ev_voice), memset(n->ev_took, 0, sizeof n->ev_took);
}

static void clear(Narrator *n)
{
    narrator_stop(n);
    clip_free(&n->lead);
    for (s32 i = 0; i < SM_CALL_COUNT; i++) clip_free(&n->call[i]);
    for (s32 i = 0; i < n->nnames; i++) clip_free(&n->name[i].c);
    n->nnames = 0;
    n->voice[0] = n->dir[0] = 0;
}

void narrator_destroy(Narrator *n)
{
    AU_OWN();
    if (!n) return;
    clear(n);
    free(n);
}

bool narrator_set_dir(Narrator *n, const char *dir)
{
    AU_OWN();
    if (!n) return false;
    clear(n);
    if (!dir || !dir[0]) return false;
    snprintf(n->dir, sizeof n->dir, "%s", dir);
    const char *slash = strrchr(dir, '/');
    snprintf(n->voice, sizeof n->voice, "%s", slash ? slash + 1 : dir);
    char path[1100];
    snprintf(path, sizeof path, "%s/lead.wav", dir);
    bool any = load(path, 0.0F, &n->lead);
    for (s32 c = 0; c < SM_CALL_COUNT; c++) {
        if (c == SM_CALL_NAME || c == SM_CALL_WINS) continue;
        snprintf(path, sizeof path, "%s/calls/%s.wav", dir, kSmCallNames[c]);
        any |= load(path, call_gain_db((SmCall)c), &n->call[c]);
    }
    if (!any) {   // (a voice whose folder isn't there: a machine without the clips)
        char tmp[1024];
        snprintf(tmp, sizeof tmp, "%s/names", dir);
        SDL_PathInfo pi;
        any = SDL_GetPathInfo(tmp, &pi);
    }
    if (!any) n->voice[0] = n->dir[0] = 0;
    return any;
}

bool narrator_set_voice(Narrator *n, const char *voice)
{
    AU_OWN();
    if (!n) return false;
    if (!voice || !voice[0]) {
        clear(n);
        return false;
    }
    char dir[1024], rel[200];
    snprintf(rel, sizeof rel, "victory/voice/%s", voice);
    sm_night_path(rel, dir, sizeof dir);   // (the voices are the night pack's: sm_path.h)
    return narrator_set_dir(n, dir);
}

const char *narrator_voice(const Narrator *n) { AU_OWN(); return n ? n->voice : ""; }
bool narrator_active(const Narrator *n) { AU_OWN(); return n && n->voice[0]; }

static const NarClip *call_clip(const Narrator *n, SmCall c)
{
    if (!n || c >= SM_CALL_COUNT) return NULL;
    if (n->call[c].d) return &n->call[c];
    if (c == SM_CALL_WINNER_IS && n->lead.d) return &n->lead;
    return NULL;
}

bool narrator_has_call(const Narrator *n, SmCall c) { AU_OWN(); return call_clip(n, c) != NULL; }
f32 narrator_call_seconds(const Narrator *n, SmCall c)
{
    AU_OWN();
    const NarClip *k = call_clip(n, c);
    return k && k->pcm.rate ? (f32)k->pcm.frames / (f32)k->pcm.rate : 0.0F;
}
f32 narrator_lead_seconds(const Narrator *n) { AU_OWN(); return narrator_call_seconds(n, SM_CALL_WINNER_IS); }

static u32 start(Narrator *n, const NarClip *k)
{
    if (!n || !n->mix || !k || !k->pcm.data) return 0;
    AuVoiceDesc d;
    memset(&d, 0, sizeof d);
    d.pcm = &k->pcm, d.vol = 1.0F, d.pan = 0.5F, d.pitch = 1.0F, d.bus = AU_BUS_VOICE, d.priority = 255, d.owner = -1;
    d.keep = 1;   // (the frontend's own clip: it plays on the night victory screen, where the games' voices are held off, au_mix.h games_quiet)
    const u32 h = au_voice_start(n->mix, &d);
    if (!h) return 0;
    s32 slot = 0;
    for (s32 i = 0; i < NAR_TRACK; i++) {   // a free slot (its voice over), else the oldest's
        if (!n->track[i] || !au_voice_alive(n->mix, n->track[i])) {
            slot = i;
            break;
        }
        slot = (i + 1) % NAR_TRACK;
    }
    n->track[slot] = h;
    return h;
}

u32 narrator_call(Narrator *n, SmCall c) { AU_OWN(); return start(n, call_clip(n, c)); }

static const NarClip *name_clip(Narrator *n, const char *id)
{
    if (!n || !n->dir[0] || !id || !id[0]) return NULL;
    for (s32 i = 0; i < n->nnames; i++)
        if (!strcmp(n->name[i].id, id)) return n->name[i].c.d ? &n->name[i].c : NULL;
    if (n->nnames >= NAR_NAMES) return NULL;
    for (const char *c = id; *c; c++)   // (an id is a file name: nothing else)
        if (!((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '_')) return NULL;
    NarName *e = &n->name[n->nnames++];
    memset(e, 0, sizeof *e);
    snprintf(e->id, sizeof e->id, "%s", id);
    char path[1200];
    snprintf(path, sizeof path, "%s/names/%s.wav", n->dir, id);
    load(path, 0.0F, &e->c);
    return e->c.d ? &e->c : NULL;
}

bool narrator_has_name(Narrator *n, const char *id) { AU_OWN(); return name_clip(n, id) != NULL; }
u32 narrator_name(Narrator *n, const char *id) { AU_OWN(); return start(n, name_clip(n, id)); }

void narrator_cancel(Narrator *n, u32 handle)
{
    AU_OWN();
    if (!n || !n->mix || !handle) return;
    au_voice_cancel(n->mix, handle);
    for (s32 i = 0; i < NAR_TRACK; i++)
        if (n->track[i] == handle) n->track[i] = 0;
    if (n->lead_voice == handle) n->lead_voice = 0;
}

u32 narrator_lead(Narrator *n)
{
    AU_OWN();
    if (!n) return 0;
    n->lead_voice = start(n, call_clip(n, SM_CALL_WINNER_IS));
    n->lead_started = n->lead_voice != 0;
    return n->lead_voice;
}

bool narrator_lead_done(const Narrator *n)
{
    AU_OWN();
    if (!n || !call_clip(n, SM_CALL_WINNER_IS)) return true;
    return n->lead_started && (!n->lead_voice || !au_voice_alive(n->mix, n->lead_voice));
}

f32 narrator_name_seconds(Narrator *n, const char *id)
{
    AU_OWN();
    const NarClip *k = name_clip(n, id);
    return k && k->pcm.rate ? (f32)k->pcm.frames / (f32)k->pcm.rate : 0.0F;
}

bool narrator_event_takes(Narrator *n, const SimEvent *ev, const char *fighter_id)
{
    AU_OWN();
    if (!narrator_active(n) || ev->kind != SM_EV_NARRATE || ev->nargs < 1 || ev->args[0] >= SM_CALL_COUNT) return false;
    if (ev->args[0] == SM_CALL_NAME) return narrator_has_name(n, fighter_id);
    if (ev->args[0] == SM_CALL_WINS) return false;
    return narrator_has_call(n, (SmCall)ev->args[0]);
}

u32 narrator_event_spawn(Narrator *n, s32 slot, const SimEvent *ev, const char *fighter_id)
{
    AU_OWN();
    if (!n || slot < 0 || slot >= FX_MAX) return 0;
    n->ev_took[slot] = true;
    n->ev_voice[slot] = ev->args[0] == SM_CALL_NAME ? narrator_name(n, fighter_id) : narrator_call(n, (SmCall)ev->args[0]);
    return n->ev_voice[slot];
}

u32 narrator_name_event(Narrator *n, s32 slot, const char *fighter_id)
{
    AU_OWN();
    if (!n || slot < 0 || slot >= FX_MAX) return 0;
    n->ev_took[slot] = true;
    n->ev_voice[slot] = narrator_name(n, fighter_id);
    return n->ev_voice[slot];
}

bool narrator_event_cancel(Narrator *n, s32 slot)
{
    AU_OWN();
    if (!n || slot < 0 || slot >= FX_MAX || !n->ev_took[slot]) return false;
    narrator_cancel(n, n->ev_voice[slot]);
    n->ev_voice[slot] = 0, n->ev_took[slot] = false;
    return true;
}

bool narrator_event_final(Narrator *n, s32 slot)
{
    AU_OWN();
    if (!n || slot < 0 || slot >= FX_MAX || !n->ev_took[slot]) return false;
    n->ev_voice[slot] = 0, n->ev_took[slot] = false;
    return true;
}

bool narrator_speaking(const Narrator *n)
{
    AU_OWN();
    if (!n || !n->mix) return false;
    for (s32 i = 0; i < NAR_TRACK; i++)
        if (n->track[i] && au_voice_alive(n->mix, n->track[i])) return true;
    return false;
}
