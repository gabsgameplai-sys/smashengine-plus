// au_musnorm.c — see au_musnorm.h.
#include "au_musnorm.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "au_clip.h"

bool au_musnorm_measure(const AuMusicSource *src, const u8 *b, size_t n, f32 secs, AuMusicLevel *out)
{
    memset(out, 0, sizeof *out);
    out->loudness_db = -100.0F;
    if (!src || !src->open || !b || !n) return false;
    AuStream s = { 0 };
    void *h = src->open(b, n, &s);
    if (!h) return false;
    bool ok = false;
    if (s.read && s.rate >= AU_MIN_SOURCE_RATE && s.rate <= AU_MAX_SOURCE_RATE) {
        u32 want = (u32)(secs * (f32)s.rate), have = 0;
        s16 *pcm = malloc(sizeof(s16) * 2 * ((size_t)want + AU_MUSIC_CHUNK));
        while (pcm && have < want) {
            u32 k = want - have < AU_MUSIC_CHUNK ? want - have : AU_MUSIC_CHUNK;
            u32 got = s.read(s.user, pcm + 2 * (size_t)have, k);
            if (!got) break;
            have += got > k ? k : got;
        }
        if (pcm && have >= s.rate / 4) {   // a quarter second at least
            out->loudness_db = au_clip_loudness(pcm, have, 2, s.rate, &out->peak);
            out->seconds = (f32)have / (f32)s.rate;
            ok = true;
        }
        free(pcm);
    }
    if (src->close) src->close(h);
    return ok;
}

f32 au_musnorm_gain(const AuMusicLevel *l, f32 level)
{
    if (!l || !(level > 0.0F) || l->loudness_db <= -99.0F) return 1.0F;
    f32 heard = l->loudness_db + 20.0F * log10f(level);
    f32 g = au_clip_norm_gain(heard, l->peak * level, AU_CLIP_TARGET_DB, AU_CLIP_PEAK_CEILING);
    if (g > AU_MUSNORM_MAX_BOOST) g = AU_MUSNORM_MAX_BOOST;
    return g;
}

// A sample of the track's bytes (its size, first and last 64 KB): a replaced track under the same id is
// another entry, without hashing a whole song.
static u64 bytes_key(const AuMusicSource *src)
{
    size_t n = src->size, k = n < 0x10000 ? n : 0x10000;
    u64 h = sm_hash64(&n, sizeof n, 0x4D55534E4F524Dull);
    if (src->bytes && k) {
        h = sm_hash64(src->bytes, k, h);
        h = sm_hash64(src->bytes + n - k, k, h);
    }
    return h;
}

static u64 source_key(const AuMusicSource *src) { return sm_cache_mix(src->source, bytes_key(src)); }

void au_musnorm_key(const AuMusicSource *src, SmCacheKey *k)
{
    *k = (SmCacheKey){ src->game, "musicgain", src->id, source_key(src), AU_MUSNORM_VERSION };
}

bool au_musnorm_cache_get(const AuMusicSource *src, AuMusicLevel *out)
{
    if (!src || !src->game || !src->id || !sm_cache_enabled()) return false;
    SmCacheKey k;
    au_musnorm_key(src, &k);
    u8 *b = NULL;
    size_t n = 0;
    bool ok = sm_cache_get(&k, &b, &n) && n == sizeof *out;
    if (ok) memcpy(out, b, sizeof *out);
    free(b);
    return ok && isfinite(out->loudness_db) && isfinite(out->peak);
}

bool au_musnorm_cache_put(const AuMusicSource *src, const AuMusicLevel *l)
{
    if (!src || !src->game || !src->id || !sm_cache_enabled()) return false;
    SmCacheKey k;
    au_musnorm_key(src, &k);
    return sm_cache_put(&k, l, sizeof *l);
}

// --- the tracker ------------------------------------------------------------------------------------

struct AuMusnormJob {
    AuMusicSource src;       // with its own copies of the strings and the bytes
    char game[16], id[96];
    u64 key;
    u8 *bytes;
    AuMusicLevel lv;
    bool ok;
    atomic_int done;
    atomic_int refs;         // the owner's and the worker's: whoever lets go last frees it
};

static void job_unref(AuMusnormJob *j)
{
    if (j && atomic_fetch_sub(&j->refs, 1) == 1) {
        free(j->bytes);
        free(j);
    }
}

static void job_run(void *arg)
{
    AuMusnormJob *j = arg;
    j->ok = au_musnorm_measure(&j->src, j->bytes, j->src.size, AU_MUSNORM_SECONDS, &j->lv);
    if (j->ok) au_musnorm_cache_put(&j->src, &j->lv);   // (sm_cache is thread-safe)
    atomic_store(&j->done, 1);
    job_unref(j);
}

void au_musnorm_init(AuMusnorm *n)
{
    memset(n, 0, sizeof *n);
    n->enabled = true;
    n->applied = 1.0F;
}

static s32 memo_find(const AuMusnorm *n, const char *game, const char *id, u64 key)
{
    for (u32 i = 0; i < n->nmemo; i++)
        if (n->memo[i].key == key && !strcmp(n->memo[i].game, game) && !strcmp(n->memo[i].id, id)) return (s32)i;
    return -1;
}

static void memo_add(AuMusnorm *n, const char *game, const char *id, u64 key, const AuMusicLevel *lv, f32 level)
{
    s32 i = memo_find(n, game, id, key);
    if (i < 0) {
        if (n->nmemo < AU_MUSNORM_MEMO) i = (s32)n->nmemo++;
        else i = (s32)(n->memo_next++ % AU_MUSNORM_MEMO);
    }
    snprintf(n->memo[i].game, sizeof n->memo[i].game, "%s", game);
    snprintf(n->memo[i].id, sizeof n->memo[i].id, "%s", id);
    n->memo[i].key = key;
    n->memo[i].lv = *lv;
    n->memo[i].level = level;
}

f32 au_musnorm_default(const AuMusnorm *n, const char *game)
{
    f32 sum = 0.0F;
    u32 c = 0;
    for (u32 i = 0; n && game && i < n->nmemo; i++)
        if (!strcmp(n->memo[i].game, game)) {
            sum += 20.0F * log10f(au_musnorm_gain(&n->memo[i].lv, n->memo[i].level));
            c++;
        }
    return c ? powf(10.0F, sum / (f32)c / 20.0F) : 1.0F;
}

static bool job_pending(const AuMusnorm *n, const char *game, const char *id, u64 key)
{
    for (u32 i = 0; i < AU_MUSNORM_JOBS; i++) {
        const AuMusnormJob *j = n->job[i];
        if (j && j->key == key && !strcmp(j->game, game) && !strcmp(j->id, id)) return true;
    }
    return false;
}

// Start measuring the track (a copy of its bytes). False if every job slot is busy (asked again next frame).
static bool job_start(AuMusnorm *n, const AuMusicSource *src, u64 key, AuMusnormRun run)
{
    u32 slot = AU_MUSNORM_JOBS;
    for (u32 i = 0; i < AU_MUSNORM_JOBS && slot == AU_MUSNORM_JOBS; i++)
        if (!n->job[i]) slot = i;
    if (slot == AU_MUSNORM_JOBS) return false;
    AuMusnormJob *j = calloc(1, sizeof *j);
    if (!j || !(j->bytes = malloc(src->size))) {
        free(j);
        return false;
    }
    memcpy(j->bytes, src->bytes, src->size);
    j->src = *src;
    snprintf(j->game, sizeof j->game, "%s", src->game);
    snprintf(j->id, sizeof j->id, "%s", src->id);
    j->src.game = j->game;
    j->src.id = j->id;
    j->src.bytes = j->bytes;   // (the same bytes: the cache key's sample matches the adapter's)
    j->key = key;
    atomic_init(&j->done, 0);
    atomic_init(&j->refs, 2);
    n->job[slot] = j;
    if (run) run(job_run, j);
    else job_run(j);
    return true;
}

// Collect finished measures into the memo.
static void jobs_poll(AuMusnorm *n)
{
    for (u32 i = 0; i < AU_MUSNORM_JOBS; i++) {
        AuMusnormJob *j = n->job[i];
        if (!j || !atomic_load(&j->done)) continue;
        if (j->ok) {
            memo_add(n, j->game, j->id, j->key, &j->lv, j->src.level);
            n->measured++;
        }
        n->job[i] = NULL;
        job_unref(j);
    }
}

static void apply(AuMusnorm *n, AuMixer *m, f32 g, u32 ramp)
{
    if (g == n->applied && m->music_norm_to == g) return;
    n->applied = g;
    au_music_set_norm(m, g, ramp);
}

void au_musnorm_frame(AuMusnorm *n, AuMixer *m, const AuMusicSource *src, bool enabled, AuMusnormRun run)
{
    jobs_poll(n);
    bool toggled = enabled != n->enabled;
    n->enabled = enabled;
    bool valid = src && src->game && src->id && src->id[0] && src->bytes && src->size && src->open;
    if (!valid) {
        n->have = false;   // (nothing playing: the gain stays until the next track sets its own)
        return;
    }
    u64 key = source_key(src);
    bool changed = !n->have || key != n->key || strcmp(n->game, src->game) || strcmp(n->id, src->id) || n->level != src->level;
    if (changed) {
        n->have = true;
        snprintf(n->game, sizeof n->game, "%s", src->game);
        snprintf(n->id, sizeof n->id, "%s", src->id);
        n->key = key;
        n->level = src->level;
        n->known = false;
        s32 i = memo_find(n, src->game, src->id, key);
        if (i >= 0) {
            n->lv = n->memo[i].lv;
            n->known = true;
        } else if (au_musnorm_cache_get(src, &n->lv)) {
            memo_add(n, src->game, src->id, key, &n->lv, src->level);
            n->known = true;
            n->cache_hits++;
        }
        // a new track: its gain at once (the adapter's own fade-in starts it); unknown, the game's default
        f32 g = !enabled ? 1.0F : n->known ? au_musnorm_gain(&n->lv, n->level) : au_musnorm_default(n, n->game);
        apply(n, m, g, 0);
    }
    if (!n->known) {
        s32 i = memo_find(n, n->game, n->id, n->key);
        if (i >= 0) {
            n->lv = n->memo[i].lv;
            n->known = true;
            if (enabled) apply(n, m, au_musnorm_gain(&n->lv, n->level), AU_MUSNORM_RAMP);   // measured meanwhile: ease to it
        } else if (!job_pending(n, n->game, n->id, n->key)) {
            job_start(n, src, key, run);
            jobs_poll(n);   // (run NULL: measured here, now)
            i = memo_find(n, n->game, n->id, n->key);
            if (i >= 0) {
                n->lv = n->memo[i].lv;
                n->known = true;
                if (enabled) apply(n, m, au_musnorm_gain(&n->lv, n->level), changed ? 0 : AU_MUSNORM_RAMP);
            }
        }
    }
    if (toggled) apply(n, m, enabled ? (n->known ? au_musnorm_gain(&n->lv, n->level) : au_musnorm_default(n, n->game)) : 1.0F, AU_MUSNORM_RAMP);
}

void au_musnorm_free(AuMusnorm *n)
{
    for (u32 i = 0; i < AU_MUSNORM_JOBS; i++) {
        job_unref(n->job[i]);
        n->job[i] = NULL;
    }
    n->have = false;
}
