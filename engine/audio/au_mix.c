// au_mix.c — the software mixer (see au_mix.h). Presentation code: libm is fine here.
#include "au_mix.h"
#include "au_own.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>


// A value from outside the mixer (a game adapter, the settings): `dflt` when not finite, else clamped.
static f32 sane(f32 x, f32 lo, f32 hi, f32 dflt)
{
    if (!isfinite(x)) return dflt;
    return x < lo ? lo : x > hi ? hi : x;
}

void au_mix_init(AuMixer *m)
{
    AU_OWN();
    memset(m, 0, sizeof *m);
    for (int b = 0; b < AU_BUS_COUNT; b++) m->bus_vol[b] = 1.0F;
    m->music_norm = m->music_norm_to = 1.0F;
    m->master = 1.0F;
    au_mix_set_policy(m, NULL);
    m->lim_gain = 1.0F;
    m->safe_gain = 0.0F;
    m->safe_to = 1.0F;
}

void au_mix_safety_reset(AuMixer *m)
{
    AU_OWN();
    m->tripped = false;
    m->safe_to = 1.0F;
    m->lim_gain = 1.0F;
    m->guard_sq = m->guard_dc[0] = m->guard_dc[1] = 0.0;
    m->guard_n = m->guard_hot = m->guard_dc_hot = 0;
    au_aux_silence(m);
}

s32 au_policy_lowest(const AuMixer *m, u8 priority)
{
    s32 best = -1;
    for (s32 i = 0; i < AU_MAX_VOICES; i++) {
        const AuVoice *v = &m->v[i];
        if (!v->active) continue;
        // a releasing voice goes first (the game lowers a key-off's priority to 1)
        u8 p = v->releasing ? 0 : v->priority;
        if (p > priority) continue;
        if (best < 0) { best = i; continue; }
        const AuVoice *b = &m->v[best];
        u8 bp = b->releasing ? 0 : b->priority;
        if (p < bp || (p == bp && v->order < b->order)) best = i;
    }
    return best;
}

void au_mix_set_policy(AuMixer *m, const AuPolicy *p)
{
    AU_OWN();
    if (p) m->policy = *p;
    else m->policy = (AuPolicy){ AU_MAX_VOICES, au_policy_lowest };
    if (m->policy.max_voices == 0 || m->policy.max_voices > AU_MAX_VOICES) m->policy.max_voices = AU_MAX_VOICES;
}

void au_mix_add_ticker(AuMixer *m, u32 period, void (*fn)(void *user), void *user)
{
    AU_OWN();
    if (m->nticker == AU_MAX_TICKERS || !period) return;
    m->ticker[m->nticker].fn = fn;
    m->ticker[m->nticker].user = user;
    m->ticker[m->nticker].period = period;
    m->ticker[m->nticker].count = 0;
    m->nticker++;
}

void au_mix_remove_tickers(AuMixer *m, void *user)
{
    AU_OWN();
    u32 k = 0;
    for (u32 i = 0; i < m->nticker; i++)
        if (m->ticker[i].user != user) m->ticker[k++] = m->ticker[i];
    m->nticker = k;
}

void au_mix_set_entity_x(AuMixer *m, s32 e, f32 x, bool known)
{
    AU_OWN();
    if (e < 0 || e >= AU_MAX_ENTITIES) return;
    m->ent_x[e] = x < -1.0F ? -1.0F : x > 1.0F ? 1.0F : x;
    m->ent_known[e] = known;
}

// --- voices ------------------------------------------------------------------------------------------

static AuVoice *from_handle(const AuMixer *m, u32 h)
{
    u32 slot = h & 0xFF;
    if (!h || slot >= AU_MAX_VOICES) return NULL;
    AuVoice *v = (AuVoice *)&m->v[slot];
    return v->active && v->handle == h ? v : NULL;
}

AuVoice *au_voice_get(AuMixer *m, u32 h) { AU_OWN(); return from_handle(m, h); }
bool au_voice_alive(const AuMixer *m, u32 h) { AU_OWN(); return from_handle(m, h) != NULL; }

u32 au_voice_start(AuMixer *m, const AuVoiceDesc *d)
{
    AU_OWN();
    if (!d->pcm || !d->pcm->data || !d->pcm->frames || !d->pcm->rate) return 0;
    if (m->tripped) return 0;
    if (m->games_quiet && !d->keep) {   // (the games' sounds held off: the frontend's own voices only)
        m->quiet_refused++;
        return 0;
    }
    if (m->games_hold && !d->keep && d->bus != AU_BUS_MUSIC) {   // (the match paused: a sound the sim didn't ask for, a ticker's or a frame's)
        m->hold_refused++;
        return 0;
    }
    // an absurd source (a corrupt header) or a non-finite control value never becomes a voice
    if (d->pcm->rate < AU_MIN_SOURCE_RATE || d->pcm->rate > AU_MAX_SOURCE_RATE || !isfinite(d->vol) ||
        !isfinite(d->pitch) || !isfinite(d->pan) || !isfinite(d->pos_weight)) {
        m->faults++;
        m->refused++;
        return 0;
    }
    u32 playing = 0;
    s32 slot = -1;
    for (s32 i = 0; i < AU_MAX_VOICES; i++) {
        if (m->v[i].active) playing++;
        else if (slot < 0) slot = i;
    }
    if (playing >= m->policy.max_voices || slot < 0) {
        slot = m->policy.steal ? m->policy.steal(m, d->priority) : -1;
        if (slot < 0) {
            m->refused++;
            return 0;
        }
        m->stolen++;
    }
    AuVoice *v = &m->v[slot];
    u32 gen = ((v->handle >> 8) + 1) & 0xFFFFFF;
    if (!gen) gen = 1;
    memset(v, 0, sizeof *v);
    v->handle = (gen << 8) | (u32)slot;
    v->active = 1;
    v->bus = (u8)d->bus;
    v->priority = d->priority;
    v->pcm = d->pcm;
    v->vol = sane(d->vol, 0.0F, 1.0F, 0.0F);
    v->pan = sane(d->pan, 0.0F, 1.0F, 0.5F);
    v->pitch = d->pitch > 0.0F ? sane(d->pitch, AU_MIN_PITCH, AU_MAX_PITCH, 1.0F) : 1.0F;
    v->step = (f32)d->pcm->rate / (f32)AU_RATE * v->pitch;
    v->env = v->env_to = 1.0F;
    v->hold = 1.0F;
    v->gain = 1.0F;
    v->rate = 1.0F;
    v->owner = d->owner;
    v->pos_weight = sane(d->pos_weight, -1.0F, 1.0F, 0.0F);
    v->tag = d->tag;
    v->keep = d->keep;
    v->label = d->label;
    v->element = d->element;
    v->order = ++m->order;
    m->started++;
    if (m->on_start) m->on_start(m->on_start_user, v);
    return v->handle;
}

static void fade(AuVoice *v, f32 to, u32 frames)
{
    v->env_to = to;
    f32 d = (to - v->env);
    if (d < 0.0F) d = -d;
    v->env_rate = frames ? d / (f32)frames : 1.0F;
    if (v->env_rate <= 0.0F) v->env_rate = 1.0F;
}

void au_voice_release(AuMixer *m, u32 h, u32 frames)
{
    AU_OWN();
    AuVoice *v = from_handle(m, h);
    if (!v || v->releasing) return;
    v->releasing = 1;
    fade(v, 0.0F, frames ? frames : 1);
}

void au_voice_fade_in(AuMixer *m, u32 h, u32 frames)
{
    AU_OWN();
    AuVoice *v = from_handle(m, h);
    if (!v || v->releasing || !frames) return;
    v->env = 0.0F;
    if (!v->ducks) fade(v, 1.0F, frames);
    else v->env_to = 0.0F;
}

void au_voice_cancel(AuMixer *m, u32 h)
{
    AU_OWN();
    AuVoice *v = from_handle(m, h);
    if (!v) return;
    v->releasing = 1;
    fade(v, 0.0F, AU_CANCEL_FRAMES);
}

void au_voice_duck(AuMixer *m, u32 h, bool on)
{
    AU_OWN();
    AuVoice *v = from_handle(m, h);
    if (!v) return;
    if (on) v->ducks++;
    else if (v->ducks) v->ducks--;
    if (!v->releasing) fade(v, v->ducks ? 0.0F : 1.0F, AU_CANCEL_FRAMES);
}

void au_voice_send(AuMixer *m, u32 h, u32 k, u8 bus, f32 level)
{
    AU_OWN();
    AuVoice *v = from_handle(m, h);
    if (!v || k >= AU_SENDS) return;
    if (!isfinite(level)) m->faults++;
    f32 sv = isfinite(level) ? sane(level, 0.0F, 1.0F, 0.0F) : 0.0F;
    bool ok = bus >= 1 && bus <= AU_AUX_BUSES && m->aux[bus - 1] && sv > 0.0F;
    v->aux[k] = ok ? bus : 0;
    v->send[k] = ok ? sv : 0.0F;
}

void au_voice_dry_off(AuMixer *m, u32 h, bool off)
{
    AU_OWN();
    AuVoice *v = from_handle(m, h);
    if (v) v->dry_off = off;   // (render_voice plays it dry while its send 0 has no bus)
}

void au_voice_stop_all(AuMixer *m)
{
    AU_OWN();
    for (s32 i = 0; i < AU_MAX_VOICES; i++)
        if (m->v[i].active) au_voice_cancel(m, m->v[i].handle);
}

void au_voice_kill_all(AuMixer *m)
{
    AU_OWN();
    for (s32 i = 0; i < AU_MAX_VOICES; i++) m->v[i].active = 0;
}

void au_voice_kill_adapters(AuMixer *m)
{
    AU_OWN();
    for (s32 i = 0; i < AU_MAX_VOICES; i++)
        if (!m->v[i].keep) m->v[i].active = 0;
}

u32 au_voice_release_adapters(AuMixer *m, u32 frames)
{
    AU_OWN();
    u32 n = 0;
    for (s32 i = 0; i < AU_MAX_VOICES; i++)
        if (m->v[i].active && !m->v[i].keep) au_voice_release(m, m->v[i].handle, frames), n++;
    return n;
}

static bool holds(const AuVoice *v) { return v->active && !v->keep && v->bus != AU_BUS_MUSIC; }

u32 au_voice_hold_games(AuMixer *m, bool on, u64 order)
{
    AU_OWN();
    u32 n = 0;
    m->games_hold = on;
    for (s32 i = 0; i < AU_MAX_VOICES; i++) {
        AuVoice *v = &m->v[i];
        if (on && holds(v) && !v->held && v->order <= order) v->held = 1, n++;
        else if (!on && v->held) v->held = 0, n++;
    }
    return n;
}

// --- music -------------------------------------------------------------------------------------------

void au_music_play(AuMixer *m, const AuStream *s, f32 vol, u32 fade_frames)
{
    AU_OWN();
    if (!s || !s->read || s->rate < AU_MIN_SOURCE_RATE || s->rate > AU_MAX_SOURCE_RATE || !isfinite(vol) || m->tripped) {
        if (s && !isfinite(vol)) m->faults++;
        return;
    }
    m->music = *s;
    m->music_gen++;
    m->music_on = true;
    m->music_vol = sane(vol, 0.0F, 1.0F, 0.0F);
    m->music_env = fade_frames ? 0.0F : 1.0F;
    m->music_env_to = 1.0F;
    m->music_env_rate = fade_frames ? 1.0F / (f32)fade_frames : 1.0F;
    m->music_pos = 0.0;
    memset(m->music_buf, 0, sizeof m->music_buf);
    m->music_have = m->music_at = 0;
}

void au_music_stop(AuMixer *m, u32 fade_frames)
{
    AU_OWN();
    if (!m->music_on) return;
    m->music_env_to = 0.0F;
    m->music_env_rate = fade_frames ? m->music_env / (f32)fade_frames : 1.0F;
    if (m->music_env_rate <= 0.0F) m->music_env_rate = 1.0F;
}

void au_music_set_norm(AuMixer *m, f32 gain, u32 ramp_frames)
{
    AU_OWN();
    gain = sane(gain, 0.0F, AU_MUSIC_NORM_MAX, 1.0F);
    m->music_norm_to = gain;
    if (!ramp_frames || !isfinite(m->music_norm)) {
        m->music_norm = gain;
        m->music_norm_step = 0.0F;
        return;
    }
    f32 d = gain - m->music_norm;
    m->music_norm_step = (d < 0.0F ? -d : d) / (f32)ramp_frames;
}

static bool music_next(AuMixer *m, s16 fr[2])
{
    if (m->music_at >= m->music_have) {
        m->music_have = m->music.read ? m->music.read(m->music.user, m->music_chunk, AU_MUSIC_CHUNK) : 0;
        m->music_at = 0;
        if (!m->music_have) return false;
    }
    fr[0] = m->music_chunk[2 * m->music_at];
    fr[1] = m->music_chunk[2 * m->music_at + 1];
    m->music_at++;
    return true;
}

static void render_music(AuMixer *m, f32 *out, u32 frames)
{
    if (!m->music_on || !m->music.rate || m->music_mute) return;   // (muted: the stream waits where it is)
    if (!isfinite(m->music_pos) || m->music_pos < 0.0 || !isfinite(m->music_env) || m->music.rate < AU_MIN_SOURCE_RATE ||
        m->music.rate > AU_MAX_SOURCE_RATE) {
        m->faults++;
        m->music_on = false;
        return;
    }
    f32 g = sane(m->music_vol, 0.0F, 1.0F, 0.0F) * sane(m->bus_vol[AU_BUS_MUSIC], 0.0F, 1.0F, 0.0F) *
            sane(m->master, 0.0F, 1.0F, 0.0F) / 32768.0F;
    f64 step = (f64)m->music.rate / (f64)AU_RATE;
    for (u32 i = 0; i < frames; i++) {
        while (m->music_pos >= 1.0) {
            m->music_buf[0][0] = m->music_buf[1][0];
            m->music_buf[0][1] = m->music_buf[1][1];
            if (!music_next(m, m->music_buf[1])) {
                m->music_on = false;
                return;
            }
            m->music_pos -= 1.0;
        }
        f32 t = (f32)m->music_pos;
        f32 l = (f32)m->music_buf[0][0] + ((f32)m->music_buf[1][0] - (f32)m->music_buf[0][0]) * t;
        f32 r = (f32)m->music_buf[0][1] + ((f32)m->music_buf[1][1] - (f32)m->music_buf[0][1]) * t;
        if (m->music_env != m->music_env_to) {
            if (m->music_env < m->music_env_to) {
                m->music_env += m->music_env_rate;
                if (m->music_env > m->music_env_to) m->music_env = m->music_env_to;
            } else {
                m->music_env -= m->music_env_rate;
                if (m->music_env <= m->music_env_to) {
                    m->music_env = m->music_env_to;
                    if (m->music_env <= 0.0F) {
                        m->music_on = false;
                        return;
                    }
                }
            }
        }
        if (m->music_norm != m->music_norm_to) {
            if (m->music_norm < m->music_norm_to) {
                m->music_norm += m->music_norm_step;
                if (m->music_norm > m->music_norm_to || m->music_norm_step <= 0.0F) m->music_norm = m->music_norm_to;
            } else {
                m->music_norm -= m->music_norm_step;
                if (m->music_norm < m->music_norm_to || m->music_norm_step <= 0.0F) m->music_norm = m->music_norm_to;
            }
        }
        f32 k = g * m->music_env * m->music_norm;
        out[2 * i] += l * k;
        out[2 * i + 1] += r * k;
        m->music_pos += step;
    }
}

// --- rendering ---------------------------------------------------------------------------------------

// The aux buses a voice feeds now (their chunk buffers) and the gain of each send (without the master: it
// applies to the bus's return). False when it feeds none.
static bool voice_sends(const AuMixer *m, const AuVoice *v, f32 g_nomaster, f32 *buf[AU_SENDS], f32 gs[AU_SENDS])
{
    bool any = false;
    for (u32 k = 0; k < AU_SENDS; k++) {
        buf[k] = NULL;
        gs[k] = 0.0F;
        AuAuxBus *b = v->aux[k] && !m->aux_bypass ? m->aux[v->aux[k] - 1] : NULL;
        if (!b || !b->fx) continue;
        buf[k] = b->buf;
        gs[k] = g_nomaster * v->send[k];
        any = true;
    }
    return any;
}

static void render_voice(AuMixer *m, AuVoice *v, f32 *out, u32 frames)
{
    if (v->held && v->hold <= 0.0F) return;   // (held: silent, its place kept)
    const AuPcm *p = v->pcm;
    f32 pan = v->pan;
    if (v->pos_weight != 0.0F && v->owner >= 0 && v->owner < AU_MAX_ENTITIES && m->ent_known[v->owner])
        pan += v->pos_weight * m->ent_x[v->owner];
    pan = sane(pan, 0.0F, 1.0F, 0.5F);
    // re-checked every render: an adapter may change a live voice through au_voice_get
    const f32 step = v->step * sane(v->rate, AU_MIN_PITCH, AU_MAX_PITCH, 1.0F);   // (the presentation's rate on the adapter's step)
    if (!isfinite(step) || step <= 0.0F || step > AU_MAX_PITCH * AU_MAX_PITCH * (f32)AU_MAX_SOURCE_RATE / (f32)AU_RATE ||
        !isfinite(v->pos) || v->pos < 0.0 || !isfinite(v->env) || !isfinite(v->env_rate)) {
        m->faults++;
        v->active = 0;
        return;
    }
    f32 gvb = sane(v->vol, 0.0F, 1.0F, 0.0F) * sane(v->gain, 0.0F, 1.0F, 1.0F) * sane(m->bus_vol[v->bus < AU_BUS_COUNT ? v->bus : 0], 0.0F, 1.0F, 0.0F);
    if (v->bed) gvb *= sane(m->music_norm, 0.0F, 4.0F, 1.0F);   // (the music's normalisation, as the music has it now)
    f32 g = gvb * sane(m->master, 0.0F, 1.0F, 0.0F) / 32768.0F;
    f32 *sb[AU_SENDS], gs[AU_SENDS];
    bool sends = voice_sends(m, v, gvb / 32768.0F, sb, gs);
    bool dry = !v->dry_off || !sb[0];
    f32 gl, gr;
    if (p->channels == 1) {
        gl = sqrtf(1.0F - pan);
        gr = sqrtf(pan);
    } else {
        gl = pan > 0.5F ? 2.0F * (1.0F - pan) : 1.0F;
        gr = pan < 0.5F ? 2.0F * pan : 1.0F;
    }
    u32 ch = p->channels == 2 ? 2 : 1;
    u32 i0f = 0;   // (a start delay: silent output frames first, the source held)
    if (v->delay) i0f = v->delay < frames ? v->delay : frames, v->delay -= i0f;
    for (u32 i = i0f; i < frames; i++) {
        if (v->pos >= (f64)p->frames) {
            if (p->loop && p->loop_start < p->frames) {
                f64 len = (f64)(p->frames - p->loop_start);
                while (v->pos >= (f64)p->frames) v->pos -= len;
            } else {
                v->active = 0;
                return;
            }
        }
        u32 i0 = (u32)v->pos;
        u32 i1 = i0 + 1;
        if (i1 >= p->frames) i1 = p->loop ? p->loop_start : i0;
        f32 t = (f32)(v->pos - (f64)i0);
        f32 l, r;
        if (ch == 1) {
            f32 s = (f32)p->data[i0] + ((f32)p->data[i1] - (f32)p->data[i0]) * t;
            l = s * gl;
            r = s * gr;
        } else {
            f32 a0 = (f32)p->data[2 * i0], a1 = (f32)p->data[2 * i1];
            f32 b0 = (f32)p->data[2 * i0 + 1], b1 = (f32)p->data[2 * i1 + 1];
            l = (a0 + (a1 - a0) * t) * gl;
            r = (b0 + (b1 - b0) * t) * gr;
        }
        if (v->env != v->env_to) {
            if (v->env < v->env_to) {
                v->env += v->env_rate;
                if (v->env > v->env_to) v->env = v->env_to;
            } else {
                v->env -= v->env_rate;
                if (v->env < v->env_to) v->env = v->env_to;
            }
        }
        if (v->releasing && v->env <= 0.0F) {
            v->active = 0;
            return;
        }
        if (v->shape_len) {   // (the presentation's envelope: hold, then a quadratic fall to the end)
            if (v->shape_pos >= v->shape_len) {
                v->active = 0;
                return;
            }
            if (v->shape_pos >= v->shape_hold) {
                const f32 x = 1.0F - (f32)(v->shape_pos - v->shape_hold) / (f32)(v->shape_len - v->shape_hold);
                l *= x * x, r *= x * x;
            }
            v->shape_pos++;
        }
        f32 e = v->env;
        if (v->held || v->hold < 1.0F) {   // (au_voice_hold_games: the fade to the hold's silence, or back from it)
            v->hold += v->held ? -1.0F / (f32)AU_HOLD_FADE : 1.0F / (f32)AU_HOLD_FADE;
            v->hold = v->hold < 0.0F ? 0.0F : v->hold > 1.0F ? 1.0F : v->hold;
            e *= v->hold;
        }
        if (dry) {
            out[2 * i] += l * g * e;
            out[2 * i + 1] += r * g * e;
        }
        if (sends)
            for (u32 k = 0; k < AU_SENDS; k++)
                if (sb[k]) {
                    sb[k][2 * i] += l * gs[k] * e;
                    sb[k][2 * i + 1] += r * gs[k] * e;
                }
        v->pos += step;
        if (v->held && v->hold <= 0.0F) return;   // (silent now: it stands here until let go)
    }
}

static bool aux_any(const AuMixer *m)
{
    for (u32 b = 0; b < AU_AUX_BUSES; b++)
        if (m->aux[b]) return true;
    return false;
}

// Is a live voice sending to bus b (1-based)?
static bool aux_fed(const AuMixer *m, u8 b)
{
    for (s32 i = 0; i < AU_MAX_VOICES; i++) {
        const AuVoice *v = &m->v[i];
        if (v->active && (v->aux[0] == b || v->aux[1] == b || v->aux[2] == b)) return true;
    }
    return false;
}

// The voices into out; with a capture, each into a scratch first (handed over), then added (`at`: the mixer's frame of out[0]).
static void render_voices(AuMixer *m, f32 *out, u32 frames, u64 at)
{
    if (!m->capture) {
        for (s32 i = 0; i < AU_MAX_VOICES; i++)
            if (m->v[i].active) render_voice(m, &m->v[i], out, frames);
        return;
    }
    const u32 cap = (u32)(sizeof m->cap_buf / sizeof m->cap_buf[0] / 2);
    for (u32 done = 0; done < frames;) {
        const u32 n = frames - done < cap ? frames - done : cap;
        for (s32 i = 0; i < AU_MAX_VOICES; i++) {
            AuVoice *v = &m->v[i];
            if (!v->active) continue;
            memset(m->cap_buf, 0, sizeof(f32) * 2 * n);
            render_voice(m, v, m->cap_buf, n);
            for (u32 k = 0; k < 2 * n; k++) out[2 * done + k] += m->cap_buf[k];
            m->capture(m->capture_user, v, m->cap_buf, n, at + done);
        }
        done += n;
    }
}

static void render_span(AuMixer *m, f32 *out, u32 frames)
{
    if (!aux_any(m) || m->aux_bypass) {   // (no effects: the voices straight into the output)
        render_voices(m, out, frames, m->frames_rendered);
        render_music(m, out, frames);
        return;
    }
    // with buses: in chunks, the voices feeding the buses, then each bus's return (x master) into the output
    for (u32 done = 0; done < frames;) {
        u32 n = frames - done < AU_AUX_CHUNK ? frames - done : AU_AUX_CHUNK;
        bool run[AU_AUX_BUSES];
        for (u32 b = 0; b < AU_AUX_BUSES; b++) {
            AuAuxBus *x = m->aux[b];
            run[b] = false;
            if (!x || !x->fx) continue;
            if (aux_fed(m, (u8)(b + 1))) x->idle = 0;
            run[b] = x->idle <= x->tail;
            if (run[b]) memset(x->buf, 0, sizeof(f32) * 2 * n);
        }
        render_voices(m, out + 2 * done, n, m->frames_rendered + done);
        f32 master = sane(m->master, 0.0F, 1.0F, 0.0F);
        for (u32 b = 0; b < AU_AUX_BUSES; b++) {
            AuAuxBus *x = m->aux[b];
            if (!x || !x->fx) continue;
            if (!run[b]) continue;   // (silent past its tail: nothing to run)
            au_aux_process(x->fx, x->buf, n);
            for (u32 i = 0; i < 2 * n; i++) out[2 * done + i] += x->buf[i] * master;
            x->idle = x->idle + n > x->idle ? x->idle + n : x->idle;
            if (x->idle > x->tail) au_aux_clear(x->fx);   // (exactly silent from here: no denormal tail)
        }
        done += n;
    }
    render_music(m, out, frames);
}

// --- effects -----------------------------------------------------------------------------------------

u8 au_aux_acquire(AuMixer *m, const AuAuxDesc *d)
{
    AU_OWN();
    if (!m || !d) return 0;
    for (u32 b = 0; b < AU_AUX_BUSES; b++)
        if (m->aux[b] && !memcmp(&m->aux[b]->desc, d, sizeof *d)) {
            m->aux[b]->refs++;
            return (u8)(b + 1);
        }
    for (u32 b = 0; b < AU_AUX_BUSES; b++) {
        if (m->aux[b]) continue;
        AuAuxBus *x = calloc(1, sizeof *x);
        if (!x) return 0;
        x->fx = au_aux_create(d);
        if (!x->fx) {
            free(x);
            m->faults++;
            return 0;
        }
        x->desc = *d;
        x->refs = 1;
        x->tail = au_aux_tail(x->fx);
        x->idle = x->tail + 1;   // (idle until fed)
        m->aux[b] = x;
        return (u8)(b + 1);
    }
    return 0;
}

void au_aux_release(AuMixer *m, u8 bus)
{
    AU_OWN();
    if (!m || bus < 1 || bus > AU_AUX_BUSES || !m->aux[bus - 1]) return;
    AuAuxBus *x = m->aux[bus - 1];
    if (--x->refs) return;
    for (s32 i = 0; i < AU_MAX_VOICES; i++)   // (a voice still sending to it plays dry from here)
        for (u32 k = 0; k < AU_SENDS; k++)
            if (m->v[i].aux[k] == bus) m->v[i].aux[k] = 0, m->v[i].send[k] = 0.0F;
    au_aux_destroy(x->fx);
    free(x);
    m->aux[bus - 1] = NULL;
}

void au_aux_silence(AuMixer *m)
{
    AU_OWN();
    for (u32 b = 0; b < AU_AUX_BUSES; b++)
        if (m->aux[b]) {
            au_aux_clear(m->aux[b]->fx);
            m->aux[b]->idle = m->aux[b]->tail + 1;
        }
}

// The last stage of every render (AU_OUT_CEILING in au_mix.h): nothing reaches the device without it.
static void safety(AuMixer *m, f32 *out, u32 frames)
{
    const f32 release = (1.0F - 0.0F) / (f32)AU_LIMIT_RELEASE_FRAMES;
    for (u32 i = 0; i < frames; i++) {
        f32 *s = &out[2 * i];
        for (int c = 0; c < 2; c++)
            if (!isfinite(s[c])) {
                s[c] = 0.0F;
                m->faults++;
            }
        // peak limiter: instant attack to the gain that keeps this frame at the ceiling, linear release
        f32 peak = fabsf(s[0]) > fabsf(s[1]) ? fabsf(s[0]) : fabsf(s[1]);
        f32 want = peak * m->lim_gain > AU_OUT_CEILING ? AU_OUT_CEILING / peak : 1.0F;
        if (want < m->lim_gain) m->lim_gain = want;
        else if (m->lim_gain < 1.0F) {
            m->lim_gain += release;
            if (m->lim_gain > want) m->lim_gain = want;
            if (m->lim_gain > 1.0F) m->lim_gain = 1.0F;
        }
        if (m->lim_gain < 1.0F) m->limited_frames++;
        // the output fade: in after init/reset, out when the guard trips
        if (m->safe_gain < m->safe_to) {
            m->safe_gain += 1.0F / (f32)AU_SAFE_FADE_IN;
            if (m->safe_gain > m->safe_to) m->safe_gain = m->safe_to;
        } else if (m->safe_gain > m->safe_to) {
            m->safe_gain -= 1.0F / (f32)AU_SAFE_FADE_OUT;
            if (m->safe_gain < m->safe_to) m->safe_gain = m->safe_to;
        }
        f32 g = m->lim_gain * m->safe_gain;
        for (int c = 0; c < 2; c++) {
            f32 x = s[c] * g;
            s[c] = x < -AU_OUT_CEILING ? -AU_OUT_CEILING : x > AU_OUT_CEILING ? AU_OUT_CEILING : x;
        }
        // runaway guard, on the output after the limiter (what would reach the speakers)
        m->guard_sq += (f64)s[0] * s[0] + (f64)s[1] * s[1];
        m->guard_dc[0] += s[0];
        m->guard_dc[1] += s[1];
        if (++m->guard_n >= AU_GUARD_WINDOW) {
            f64 n = (f64)m->guard_n;
            f64 rms = sqrt(m->guard_sq / (2.0 * n));
            f64 dc = fabs(m->guard_dc[0] / n) > fabs(m->guard_dc[1] / n) ? fabs(m->guard_dc[0] / n) : fabs(m->guard_dc[1] / n);
            m->guard_hot = rms > AU_GUARD_RMS ? m->guard_hot + 1 : 0;
            m->guard_dc_hot = dc > AU_GUARD_DC ? m->guard_dc_hot + 1 : 0;
            if (!m->tripped && (m->guard_hot >= AU_GUARD_WINDOWS || m->guard_dc_hot >= AU_GUARD_WINDOWS)) {
                m->tripped = true;
                m->trips++;
                m->safe_to = 0.0F;
                au_voice_stop_all(m);
                au_music_stop(m, AU_SAFE_FADE_OUT);
            }
            m->guard_sq = m->guard_dc[0] = m->guard_dc[1] = 0.0;
            m->guard_n = 0;
        }
    }
}

void au_mix_render(AuMixer *m, f32 *out, u32 frames)
{
    AU_OWN();
    memset(out, 0, sizeof(f32) * 2 * frames);
    u32 done = 0;
    while (done < frames) {
        u32 span = frames - done;
        for (u32 t = 0; t < m->nticker; t++) {
            u32 left = m->ticker[t].period - m->ticker[t].count;
            if (left < span) span = left;
        }
        if (span) render_span(m, out + 2 * done, span);
        done += span;
        m->frames_rendered += span;
        for (u32 t = 0; t < m->nticker; t++) {
            m->ticker[t].count += span;
            if (m->ticker[t].count >= m->ticker[t].period) {
                m->ticker[t].count = 0;
                if (!m->games_hold) m->ticker[t].fn(m->ticker[t].user);   // (the games' sound scripts wait out a pause: au_voice_hold_games)
            }
        }
    }
    safety(m, out, frames);
}
