// packplay.c — see packplay.h.
#include "packplay.h"
#include "au_own.h"

#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "au_clip.h"
#include "stb_image.h"   // (app/css: cssview.c holds the implementation)

#define CUE_CAP 4            // voices one cue keeps at a time (the oldest given way)
#define CUE_CAP_LONG 2       // ... a long clip
#define LONG_CLIP_S 2.0F
// The mixer plays no voice above its own level (au_mix.c clamps a voice's volume to 1), and a cue's gain_db may lift a clip (the guns):
// the pack's mix runs this much lower and is brought back up as it is added, before the sum's limiter. Also the most a cue can be lifted.
#define PACK_HEADROOM 4.0F   // 12 dB

typedef struct PkClip {
    s16 *data;
    AuPcm pcm;
    bool ok;
} PkClip;

struct PackPlayer {
    AuMixer mix;
    bool offline;
    char folder[512], rel[160];
    ThemePack *pack;
    PkClip clip[PACK_CLIPS_MAX];
    SDL_Thread *th;
    SDL_AtomicInt done, abort;
    u32 gen;                            // the selection's generation (the thread works on the one it was started for)
    u8 *img;
    u32 img_w, img_h, img_serial;
    u32 vh[PACK_CUES_MAX][CUE_CAP];     // each cue's voices, oldest first by start order
    u64 vorder[PACK_CUES_MAX][CUE_CAP];
    u64 order;
    bool mute;
    f32 duck, duck_to, sfx;
    f32 lim;                            // the sum's peak limiter (packplay_render_add): its gain now, 1 = untouched
    PackMarker mk[PACK_MARKERS];
    u32 mk_gen[PACK_MARKERS];
    u8 *vic_bytes;
    AuClipStream *vic;
    bool vic_fading;
    PackPlayStatus st;
    u32 failed_logged;
};

PackPlayer *packplay_create(bool offline)
{
    AU_OWN();
    PackPlayer *pp = calloc(1, sizeof *pp);
    au_mix_init(&pp->mix);
    pp->offline = offline;
    pp->duck = pp->duck_to = 1.0F;
    pp->lim = 1.0F;
    return pp;
}

static u8 *read_file(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len <= 0 || len > (256l << 20)) { fclose(f); return NULL; }
    u8 *b = malloc((size_t)len);
    if (b && fread(b, 1, (size_t)len, f) != (size_t)len) { free(b); b = NULL; }
    fclose(f);
    if (b) *n = (size_t)len;
    return b;
}

static void join(const PackPlayer *pp, const char *rel, char *out, size_t n) { snprintf(out, n, "%s/%s", pp->folder, rel); }

// The decode job: every clip of the pack, then the marker's picture.
static int load_job(void *user)
{
    PackPlayer *pp = user;
    const ThemePack *p = pp->pack;
    u32 missing = 0;
    for (u32 i = 0; i < p->nclips && !SDL_GetAtomicInt(&pp->abort); i++) {
        char path[768];
        join(pp, p->clips[i], path, sizeof path);
        size_t n = 0;
        u8 *b = read_file(path, &n);
        u32 frames = 0, ch = 0, rate = 0;
        s16 *pcm = b ? au_clip_decode(b, n, &frames, &ch, &rate) : NULL;
        free(b);
        if (!pcm || !frames) {
            free(pcm);
            missing++;
            continue;
        }
        PkClip *c = &pp->clip[i];
        c->data = pcm;
        c->pcm = (AuPcm){ pcm, frames, rate, (u8)ch, 0, 0 };
        pp->st.bytes += (u64)frames * ch * 2;
        SDL_MemoryBarrierRelease();
        c->ok = true;
        pp->st.loaded++;
    }
    pp->st.failed = missing;
    if (missing) SDL_Log("pack: %u of %u clips missing or not decodable in %s (skipped)", (unsigned)missing, (unsigned)p->nclips, pp->rel);
    if (p->hit_marker[0] && !SDL_GetAtomicInt(&pp->abort)) {
        char path[768];
        join(pp, p->hit_marker, path, sizeof path);
        int w = 0, h = 0, comp = 0;
        u8 *px = stbi_load(path, &w, &h, &comp, 4);
        if (px) {
            pp->img = px, pp->img_w = (u32)w, pp->img_h = (u32)h;
            SDL_MemoryBarrierRelease();
            pp->img_serial++;
        } else SDL_Log("pack: the hit marker picture %s is missing (no marker)", p->hit_marker);
    }
    SDL_SetAtomicInt(&pp->done, 1);
    return 0;
}

static void unload(PackPlayer *pp)
{
    if (pp->th) {
        SDL_SetAtomicInt(&pp->abort, 1);
        SDL_WaitThread(pp->th, NULL);
        pp->th = NULL;
    }
    SDL_SetAtomicInt(&pp->abort, 0);
    au_voice_kill_all(&pp->mix);
    packplay_victory_music(pp, false);
    for (u32 i = 0; i < PACK_CLIPS_MAX; i++) free(pp->clip[i].data);
    memset(pp->clip, 0, sizeof pp->clip);
    if (pp->img) stbi_image_free(pp->img);
    pp->img = NULL, pp->img_w = pp->img_h = 0;
    free(pp->pack);
    pp->pack = NULL;
    memset(pp->vh, 0, sizeof pp->vh);
    memset(pp->mk, 0, sizeof pp->mk);
    SDL_SetAtomicInt(&pp->done, 0);
    memset(&pp->st, 0, sizeof pp->st);
}

void packplay_destroy(PackPlayer *pp)
{
    AU_OWN();
    if (!pp) return;
    unload(pp);
    free(pp);
}

void packplay_select(PackPlayer *pp, const char *folder, const char *rel)
{
    AU_OWN();
    if (!pp) return;
    if (!folder) folder = "";
    if (!rel) rel = "";
    if (!strcmp(folder, pp->folder) && !strcmp(rel, pp->rel)) return;
    unload(pp);
    snprintf(pp->folder, sizeof pp->folder, "%s", folder);
    snprintf(pp->rel, sizeof pp->rel, "%s", rel);
    if (!folder[0] || !rel[0]) return;
    char path[768];
    join(pp, rel, path, sizeof path);
    size_t n = 0;
    u8 *b = read_file(path, &n);
    if (!b) {
        SDL_Log("pack: %s not found (no sound pack)", path);
        return;
    }
    char *text = realloc(b, n + 1);
    text[n] = 0;
    ThemePack *p = calloc(1, sizeof *p);
    char err[160];
    if (themepack_parse(p, text, err, sizeof err)) {
        SDL_Log("pack: %s: %s (no sound pack)", path, err);
        free(p);
        free(text);
        return;
    }
    free(text);
    pp->pack = p;
    pp->gen++;
    pp->st.clips = p->nclips;
    SDL_Log("pack: %s: %u cues, %u clips (decoding%s)", pp->rel, (unsigned)p->ncues, (unsigned)p->nclips, pp->offline ? " now" : " in the background");
    if (pp->offline) load_job(pp);
    else pp->th = SDL_CreateThread(load_job, "packload", pp);
}

const ThemePack *packplay_pack(const PackPlayer *pp) { AU_OWN(); return pp ? pp->pack : NULL; }
bool packplay_ready(const PackPlayer *pp) { AU_OWN(); return pp && pp->pack && SDL_GetAtomicInt((SDL_AtomicInt *)&pp->done); }

void packplay_volumes(PackPlayer *pp, f32 master, f32 sfx, f32 music)
{
    AU_OWN();
    if (!pp) return;
    pp->mix.master = master;
    pp->sfx = sfx;
    pp->mix.bus_vol[AU_BUS_MUSIC] = music / PACK_HEADROOM;
}

void packplay_render_add(PackPlayer *pp, f32 *out, u32 frames)
{
    AU_OWN();
    if (!pp || (!pp->pack && !pp->mix.music_on)) return;
    static f32 buf[4096 * 2];
    for (u32 at = 0; at < frames;) {
        u32 n = frames - at > 4096 ? 4096 : frames - at;
        const f32 step = (pp->duck_to - pp->duck) * (f32)n / (0.15F * (f32)AU_RATE);
        pp->duck = fabsf(pp->duck_to - pp->duck) <= fabsf(step) ? pp->duck_to : pp->duck + step;
        pp->mix.bus_vol[AU_BUS_SFX] = pp->mix.bus_vol[AU_BUS_VOICE] = pp->sfx * pp->duck;
        au_mix_render(&pp->mix, buf, n);
        // The pack sits above the game's finished mix, so a loud cue over a loud hit passes the ceiling: the sum is limited as au_mix.c's
        // safety stage does it (instant attack, linear release), not cut flat.
        for (u32 i = 0; i < n; i++) {
            f32 *o = &out[2 * (at + i)];
            const f32 l = o[0] + buf[2 * i] * PACK_HEADROOM, r = o[1] + buf[2 * i + 1] * PACK_HEADROOM;
            const f32 peak = fabsf(l) > fabsf(r) ? fabsf(l) : fabsf(r);
            const f32 want = peak > AU_OUT_CEILING ? AU_OUT_CEILING / peak : 1.0F;
            pp->lim += 1.0F / (f32)AU_LIMIT_RELEASE_FRAMES;
            if (pp->lim > want) pp->lim = want;
            o[0] = l * pp->lim, o[1] = r * pp->lim;
        }
        at += n;
    }
}

static u32 start_clip(PackPlayer *pp, s32 cue, s32 clip, f32 gain, bool force)
{
    if (!pp->pack || clip < 0 || clip >= (s32)pp->pack->nclips || cue < 0 || cue >= (s32)pp->pack->ncues) return 0;
    if (pp->mute && !force) return 0;
    const PkClip *c = &pp->clip[clip];
    if (!c->ok) {
        pp->st.silent++;
        return 0;
    }
    SDL_MemoryBarrierAcquire();
    const u32 cap = (f32)c->pcm.frames / (f32)c->pcm.rate > LONG_CLIP_S ? CUE_CAP_LONG : CUE_CAP;
    // the cue's voices: a finished one's slot is free; at the cap the oldest gives way
    s32 free_slot = -1, oldest = -1;
    for (u32 i = 0; i < cap; i++) {
        if (pp->vh[cue][i] && !au_voice_alive(&pp->mix, pp->vh[cue][i])) pp->vh[cue][i] = 0;
        if (!pp->vh[cue][i]) { if (free_slot < 0) free_slot = (s32)i; }
        else if (oldest < 0 || pp->vorder[cue][i] < pp->vorder[cue][oldest]) oldest = (s32)i;
    }
    if (free_slot < 0) {
        au_voice_release(&pp->mix, pp->vh[cue][oldest], AU_RATE / 100);
        pp->st.stolen++;
        free_slot = oldest;
    }
    AuVoiceDesc d = { &c->pcm, (gain > PACK_HEADROOM ? PACK_HEADROOM : gain) / PACK_HEADROOM, 0.5F, 1.0F, AU_BUS_SFX, 1, -1, 0.0F, 0, 0, 0 };
    const u32 h = au_voice_start(&pp->mix, &d);
    pp->vh[cue][free_slot] = h, pp->vorder[cue][free_slot] = ++pp->order;
    if (h) pp->st.started++;
    return h;
}

u32 packplay_start(PackPlayer *pp, s32 cue, s32 clip, f32 gain) { AU_OWN(); return pp ? start_clip(pp, cue, clip, gain, false) : 0; }

void packplay_cancel(PackPlayer *pp, u32 handle)
{
    AU_OWN();
    if (!pp || !handle) return;
    au_voice_cancel(&pp->mix, handle);
    pp->st.cancelled++;
}

u32 packplay_cue_now_scaled(PackPlayer *pp, PackEvent ev, u32 salt, f32 scale)
{
    AU_OWN();
    if (!pp || !pp->pack) return 0;
    const s32 ci = themepack_next_cue(pp->pack, ev, 0);
    if (ci < 0) return 0;
    const PackCue *c = &pp->pack->cue[ci];
    const u32 h = pack_hash(0x4D4C47u, salt, -1, ev, (u32)ci);
    return start_clip(pp, ci, pack_pick(c, h), powf(10.0F, c->gain_db / 20.0F) * scale, true);
}

u32 packplay_cue_at(PackPlayer *pp, PackEvent ev, u32 salt, f32 scale, f64 at_s)
{
    AU_OWN();
    if (!pp || !pp->pack) return 0;
    const s32 ci = themepack_next_cue(pp->pack, ev, 0);
    if (ci < 0) return 0;
    const PackCue *c = &pp->pack->cue[ci];
    const s32 clip = pack_pick(c, pack_hash(0x4D4C47u, salt, -1, ev, (u32)ci));
    if (clip < 0 || clip >= (s32)pp->pack->nclips || !pp->clip[clip].ok) return 0;
    const AuPcm *pcm = &pp->clip[clip].pcm;
    const f64 frame = at_s > 0.0 ? at_s * (f64)pcm->rate : 0.0;
    if (frame >= (f64)pcm->frames) return 0;
    const u32 h = start_clip(pp, ci, clip, powf(10.0F, c->gain_db / 20.0F) * scale, true);
    AuVoice *v = h ? au_voice_get(&pp->mix, h) : NULL;
    if (v && frame > 0.0) v->pos = frame, au_voice_fade_in(&pp->mix, h, AU_RATE / 50);
    return h;
}

bool packplay_voice_at(PackPlayer *pp, u32 handle, f64 *at_s)
{
    AU_OWN();
    AuVoice *v = pp && handle ? au_voice_get(&pp->mix, handle) : NULL;
    if (!v || !v->pcm || !v->pcm->rate) return false;
    if (at_s) *at_s = v->pos / (f64)v->pcm->rate;
    return true;
}

void packplay_release(PackPlayer *pp, u32 handle, f32 fade_s)
{
    AU_OWN();
    if (pp && handle && au_voice_alive(&pp->mix, handle)) au_voice_release(&pp->mix, handle, (u32)(fade_s * (f32)AU_RATE) + 1u);
}

void packplay_release_all(PackPlayer *pp, f32 fade_s)
{
    AU_OWN();
    if (!pp) return;
    for (u32 c = 0; c < PACK_CUES_MAX; c++)
        for (u32 i = 0; i < CUE_CAP; i++)
            if (pp->vh[c][i]) packplay_release(pp, pp->vh[c][i], fade_s);
}

bool packplay_music_path(const PackPlayer *pp, s32 which, char *out, size_t n)
{
    AU_OWN();
    if (out && n) out[0] = 0;
    if (!pp || !pp->pack) return false;
    const char *rel = which == 0 ? pp->pack->music_cinematic : pp->pack->music_victory;
    if (!rel[0]) return false;
    snprintf(out, n, "%s/%s", pp->folder, rel);
    return true;
}

void packplay_duck(PackPlayer *pp, f32 gain)
{
    AU_OWN();
    if (pp) pp->duck_to = gain < 0.0F ? 0.0F : gain > 1.0F ? 1.0F : gain;
}

void packplay_victory_music(PackPlayer *pp, bool on)
{
    AU_OWN();
    if (!pp) return;
    if (!on) {
        if (pp->vic && pp->mix.music_on && !pp->vic_fading) au_music_stop(&pp->mix, AU_RATE / 4), pp->vic_fading = true;   // (kept open while it fades)
        return;
    }
    if (pp->vic && pp->mix.music_on && !pp->vic_fading) return;
    pp->vic_fading = false;
    char path[768];
    if (!packplay_music_path(pp, 1, path, sizeof path)) return;
    if (pp->vic) { au_music_stop(&pp->mix, 0); au_clip_stream_close(pp->vic); pp->vic = NULL; }
    free(pp->vic_bytes);
    pp->vic_bytes = NULL;
    size_t n = 0;
    pp->vic_bytes = read_file(path, &n);
    if (!pp->vic_bytes) return;
    pp->vic = au_clip_stream_open(pp->vic_bytes, n, true, 1.0F);
    if (!pp->vic) return;
    const AuStream as = au_clip_stream_au(pp->vic);
    au_music_play(&pp->mix, &as, 1.0F, AU_RATE / 20);
}

bool packplay_marker_image(const PackPlayer *pp, const u8 **rgba, u32 *w, u32 *h, u32 *serial)
{
    if (!pp || !pp->img) return false;
    SDL_MemoryBarrierAcquire();
    *rgba = pp->img, *w = pp->img_w, *h = pp->img_h, *serial = pp->img_serial;
    return true;
}

u32 packplay_marker_start(PackPlayer *pp, u64 tick, f32 x, f32 y, f32 big)
{
    AU_OWN();
    if (!pp) return 0;
    s32 slot = -1;
    for (u32 i = 0; i < PACK_MARKERS; i++)
        if (!pp->mk[i].live) { slot = (s32)i; break; }
    if (slot < 0) {   // all busy: the oldest is replaced
        slot = 0;
        for (u32 i = 1; i < PACK_MARKERS; i++)
            if (pp->mk[i].tick < pp->mk[slot].tick) slot = (s32)i;
    }
    pp->mk[slot] = (PackMarker){ true, tick, x, y, big };
    pp->mk_gen[slot]++;
    return (pp->mk_gen[slot] << 8) | (u32)(slot + 1);
}

void packplay_marker_cancel(PackPlayer *pp, u32 id)
{
    AU_OWN();
    if (!pp || !id) return;
    const u32 slot = (id & 0xFF) - 1;
    if (slot < PACK_MARKERS && pp->mk_gen[slot] == (id >> 8)) pp->mk[slot].live = false;
}

const PackMarker *packplay_markers(PackPlayer *pp, u64 now, u32 *n)
{
    for (u32 i = 0; i < PACK_MARKERS; i++)
        if (pp->mk[i].live && (now > pp->mk[i].tick + 16 || now + 60 < pp->mk[i].tick)) pp->mk[i].live = false;
    if (n) *n = PACK_MARKERS;
    return pp->mk;
}

void packplay_marker_look(f32 age, f32 *scale, f32 *alpha)
{
    // popped in on one frame at full size, a small kick (a quick swell) over the first ticks, held to ~8, then shrunk and faded out by ~14
    *scale = 0.0F, *alpha = 0.0F;
    if (age < 0.0F || age >= 14.0F) return;
    f32 s = 1.0F;
    if (age < 3.0F) s = 1.0F + 0.25F * (1.0F - age / 3.0F);   // the kick: 1.25 down to 1
    if (age > 8.0F) {
        const f32 u = (age - 8.0F) / 6.0F;
        s = 1.0F - 0.3F * u;
        *alpha = 1.0F - u;
    } else *alpha = 1.0F;
    *scale = s;
}

