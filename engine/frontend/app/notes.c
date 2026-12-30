// notes.c — every local match recorded, and push-to-talk voice notes pinned to its ticks (see notes.h).
#include "notes.h"

#if SM_PLAYTEST_NOTES
#include <SDL3/SDL.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifndef _WIN32
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
#endif

#include "applog.h"
#include "hud.h"
#include "netplay.h"
#include "playtest.h"
#include "replay.h"
#include "sm_cache.h"
#include "sm_player.h"

#define NOTES_SILENT_PEAK 33   // a clip whose loudest sample is under this (-60 dBFS) is silence, not speech

#define NOTES_RATE 16000                  // whisper.cpp's input: 16 kHz mono
#define NOTES_CAP_SAMPLES (NOTES_RATE * 300)   // a note's longest clip (5 minutes; the rest is cut)
#define NOTES_POOL 2                      // snapshot buffers (a match's first state, until the writer has it on disk)

static const char *const kGame[MGAME_COUNT] = { "ssb64", "melee", "brawl", "sm4sh", "ultimate" };

// --- the writer's queue ------------------------------------------------------------------------

enum { C_BEGIN, C_TICK, C_END, C_MARKER, C_PLACE, C_MIC_START, C_MIC_STOP };

typedef struct Begin {
    char dir[1024];
    u64 seed, assets_hash, tick0, start_tick;
    char desc[1024];
    char *setup;            // setup.json (malloc'd)
    MatchDesc md;
    s32 snap;               // the pool's buffer, -1 none
} Begin;

typedef struct NoteMeta {   // a released note, to the transcription thread
    char dir[1024];
    u32 n;
    u64 tick, tick_rel, mtick, mtick_rel;
    bool after;             // pressed after the match ended (attached to the last one)
    char wall[32];
    char players[4096];     // a JSON array: each player's fighter, percent, stocks, place and state at the press
    s16 *pcm;
    u32 npcm;
} NoteMeta;

typedef struct Cmd {
    u8 kind;
    u32 n;
    u64 tick, sum;
    PadFrame in[SESSION_MAX_PLAYERS];
    void *p;
} Cmd;

typedef struct NoteRec {    // the transcription thread's notes (notes.jsonl is rewritten from these)
    char dir[1024];
    u32 n;
    u64 tick, tick_rel, mtick, mtick_rel;
    bool after;
    char wall[32], players[4096];
    double seconds, took_s;
    char status[16];
    char err[160];
    char *text;
} NoteRec;

#define NOTES_RECENT 6   // the states before the current one a note names, per player
typedef struct PlayerState {
    s32 ent, id;          // the body (entity index) and its state now; ent -1: none yet
    char name[32];
    u32 n, head;          // the ring of the states it left: each one's id, name and the tick it ended, newest at head
    struct { s32 id; u64 end; char name[32]; } recent[NOTES_RECENT];
} PlayerState;

static struct {
    bool init, on;
    char root[1024];
    char wav_path[1024];
    // the writer
    SDL_Mutex *mu;
    SDL_Condition *cv;
    Cmd *q;
    s32 nq, capq;
    bool quit;
    SDL_Thread *writer;
    size_t state_n;
    u8 *pool[NOTES_POOL];
    SDL_AtomicInt pool_busy[NOTES_POOL];
    // the writer's own: the open recording
    ReplayWriter w;
    FILE *wf;
    bool won;
    char wdir[1024];
    // capture
    SDL_AudioStream *mic;
    bool mic_tried;
    s16 *cap;
    SDL_AtomicInt cap_pos, capturing;
    s16 *wav;
    u32 nwav;
    u64 wav_start_ns;
    // transcription
    SDL_Mutex *tmu;
    SDL_Condition *tcv;
    NoteMeta **jobs;
    s32 njobs, capjobs;
    bool tquit, tbusy;
    SDL_Thread *trans;
    char whisper[1024], model[1024];
    NoteRec *recs;
    s32 nrecs, caprecs;
    // results for the HUD (the transcription thread -> the main thread)
    SDL_Mutex *rmu;
    char res[512];
    u32 res_n;
    bool res_new, res_ok;
    // the main thread's
    bool rec_on, in_match;
    char rec_dir[1024], last_dir[1024], last_name[256];
    u64 start_tick, next_tick, last_tick;
    u32 match_count;
    u32 note_n;
    bool key, key_note;      // the key is held; it started a note
    u64 press_tick, press_ns;
    u32 press_n;
    NoteMeta *press;
    // each player's state as the recorded ticks went (the main thread's): the current one and the last few before it, so a
    // note pressed just after a move (the player back in Wait, the usual case) still names the move ("recent")
    PlayerState pst[SESSION_MAX_PLAYERS];
    // the HUD
    u64 saved_until_ns, text_until_ns;
    char hud_saved[64], hud_text[512];
    bool hud_ok, transcribing;
    u32 pending;             // notes released, transcripts not back yet
    // frame times (the measurement around a match's end and a note)
    struct { u64 t, ns; } ft[2048];
    u32 nft;
    struct { const char *what; u64 t; } ev[16];
    s32 nev;
} G;

static void push(const Cmd *c)
{
    SDL_LockMutex(G.mu);
    if (G.nq == G.capq) {
        s32 cap = G.capq ? G.capq * 2 : 8192;
        Cmd *q = realloc(G.q, (size_t)cap * sizeof *q);
        if (!q) {
            SDL_UnlockMutex(G.mu);
            return;
        }
        G.q = q, G.capq = cap;
    }
    G.q[G.nq++] = *c;
    SDL_SignalCondition(G.cv);
    SDL_UnlockMutex(G.mu);
}

static void event(const char *what, u64 now)
{
    if (G.nev < (s32)(sizeof G.ev / sizeof G.ev[0])) G.ev[G.nev].what = what, G.ev[G.nev++].t = now;
}

// --- small file helpers --------------------------------------------------------------------------

static bool write_file(const char *path, const void *data, size_t n)
{
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    bool ok = fwrite(data, 1, n, f) == n;
    return fclose(f) == 0 && ok;
}

static void json_str(FILE *f, const char *s)
{
    fputc('"', f);
    for (; s && *s; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch == '"' || ch == '\\') fprintf(f, "\\%c", ch);
        else if (ch == '\n') fputs("\\n", f);
        else if (ch == '\r') fputs("\\r", f);
        else if (ch == '\t') fputs("\\t", f);
        else if (ch < 0x20) fprintf(f, "\\u%04x", ch);
        else fputc(ch, f);
    }
    fputc('"', f);
}

// A JSON string's characters into a buffer (no quotes): labels in setup.json and the players' array.
static void json_esc(char *out, size_t n, const char *s)
{
    size_t k = 0;
    for (; s && *s && k + 7 < n; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch == '"' || ch == '\\') out[k++] = '\\', out[k++] = (char)ch;
        else if (ch < 0x20) k += (size_t)snprintf(out + k, n - k, "\\u%04x", ch);
        else out[k++] = (char)ch;
    }
    out[k] = 0;
}

static void put_le(u8 *p, u32 v, s32 n)
{
    for (s32 i = 0; i < n; i++) p[i] = (u8)(v >> (8 * i));
}

static void wav_write(const char *path, const s16 *pcm, u32 n)
{
    FILE *f = fopen(path, "wb");
    if (!f) return;
    u8 h[44];
    const u32 data = n * 2u;
    memcpy(h, "RIFF", 4), put_le(h + 4, 36u + data, 4), memcpy(h + 8, "WAVEfmt ", 8);
    put_le(h + 16, 16, 4), put_le(h + 20, 1, 2), put_le(h + 22, 1, 2);                  // PCM, mono
    put_le(h + 24, NOTES_RATE, 4), put_le(h + 28, NOTES_RATE * 2u, 4), put_le(h + 32, 2, 2), put_le(h + 34, 16, 2);
    memcpy(h + 36, "data", 4), put_le(h + 40, data, 4);
    fwrite(h, 1, sizeof h, f);
    for (u32 i = 0; i < n; i++) {   // little-endian samples
        u8 b[2];
        put_le(b, (u16)pcm[i], 2);
        fwrite(b, 1, 2, f);
    }
    fclose(f);
}

// --- the microphone (the writer thread opens it; SDL's audio thread fills the capture buffer) ------

static void SDLCALL mic_cb(void *user, SDL_AudioStream *st, int additional, int total)
{
    (void)user, (void)total;
    s16 tmp[2048];
    while (additional > 0) {
        int want = additional < (int)sizeof tmp ? additional : (int)sizeof tmp;
        int got = SDL_GetAudioStreamData(st, tmp, want);
        if (got <= 0) break;
        additional -= got;
        if (!SDL_GetAtomicInt(&G.capturing)) continue;
        int pos = SDL_GetAtomicInt(&G.cap_pos), k = got / 2;
        if (pos + k > NOTES_CAP_SAMPLES) k = NOTES_CAP_SAMPLES - pos;
        if (k > 0) memcpy(G.cap + pos, tmp, (size_t)k * 2u), SDL_SetAtomicInt(&G.cap_pos, pos + k);
    }
}

static void mic_start(void)
{
    SDL_SetAtomicInt(&G.cap_pos, 0);
    if (G.wav) {   // --note-wav: the file stands in for the microphone (no device is opened)
        G.wav_start_ns = SDL_GetTicksNS();
        SDL_SetAtomicInt(&G.capturing, 1);
        return;
    }
    if (!G.mic && !G.mic_tried) {   // the first press: the device (and the system's permission prompt) only now
        G.mic_tried = true;
        if (!SDL_WasInit(SDL_INIT_AUDIO)) SDL_InitSubSystem(SDL_INIT_AUDIO);
        const SDL_AudioSpec spec = { SDL_AUDIO_S16, 1, NOTES_RATE };
        G.mic = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, &spec, mic_cb, NULL);
        if (!G.mic) SDL_Log("notes: no microphone (%s): notes are kept without audio", SDL_GetError());
        else {
            const char *nm = SDL_GetAudioDeviceName(SDL_GetAudioStreamDevice(G.mic));
            SDL_Log("notes: microphone opened (%s)", nm ? nm : "default");
        }
    }
    SDL_SetAtomicInt(&G.capturing, 1);
    if (G.mic) SDL_ResumeAudioStreamDevice(G.mic);
}

static void mic_stop(NoteMeta *m)
{
    SDL_SetAtomicInt(&G.capturing, 0);
    u32 n;
    if (G.wav) {
        const u64 held = SDL_GetTicksNS() - G.wav_start_ns;
        n = (u32)(held * NOTES_RATE / 1000000000ull);
        if (n > G.nwav) n = G.nwav;
        if (n > NOTES_CAP_SAMPLES) n = NOTES_CAP_SAMPLES;
        memcpy(G.cap, G.wav, (size_t)n * 2u);
    } else {
        if (G.mic) SDL_PauseAudioStreamDevice(G.mic);
        n = (u32)SDL_GetAtomicInt(&G.cap_pos);
    }
    m->pcm = n ? malloc((size_t)n * 2u) : NULL;
    m->npcm = m->pcm ? n : 0;
    if (m->pcm) memcpy(m->pcm, G.cap, (size_t)n * 2u);
    SDL_LockMutex(G.tmu);
    if (G.njobs == G.capjobs) {
        s32 cap = G.capjobs ? G.capjobs * 2 : 16;
        NoteMeta **j = realloc(G.jobs, (size_t)cap * sizeof *j);
        if (j) G.jobs = j, G.capjobs = cap;
    }
    if (G.njobs < G.capjobs) G.jobs[G.njobs++] = m;
    else free(m->pcm), free(m);
    SDL_SignalCondition(G.tcv);
    SDL_UnlockMutex(G.tmu);
}

// --- the writer thread ----------------------------------------------------------------------------

static void rec_close(void)
{
    if (!G.won) return;
    G.w.failed = false;   // (replay_end patches the count of what was written)
    replay_end(&G.w);
    const u64 ticks = G.w.ticks;
    replay_free(&G.w);
    if (G.wf) fclose(G.wf);
    G.wf = NULL;
    G.won = false;
    SDL_Log("notes: recording %s closed (%llu ticks)", G.wdir, (unsigned long long)ticks);
}

static void rec_open(Begin *b)
{
    rec_close();
    SDL_CreateDirectory(b->dir);
    char p[1100];
    snprintf(G.wdir, sizeof G.wdir, "%s", b->dir);
    snprintf(p, sizeof p, "%s/setup.json", b->dir);
    if (b->setup) write_file(p, b->setup, strlen(b->setup));
    snprintf(p, sizeof p, "%s/match.desc", b->dir);
    write_file(p, &b->md, sizeof b->md);
    if (b->snap >= 0) {
        snprintf(p, sizeof p, "%s/snapshot.bin", b->dir);
        write_file(p, G.pool[b->snap], G.state_n);
        SDL_SetAtomicInt(&G.pool_busy[b->snap], 0);
    }
    snprintf(p, sizeof p, "%s/match.smrep.markers", b->dir);
    write_file(p, "", 0);
    snprintf(p, sizeof p, "%s/match.smrep.places", b->dir);
    write_file(p, "", 0);
    snprintf(p, sizeof p, "%s/match.smrep", b->dir);
    G.wf = fopen(p, "wb");
    if (!G.wf) {
        SDL_Log("notes: can't write %s", p);
        return;
    }
    ReplayHeader h = { .lanes = SESSION_MAX_PLAYERS, .seed = b->seed, .build_id = NETPLAY_BUILD_ID, .assets_hash = b->assets_hash,
                       .tick0_checksum = b->tick0, .start_tick = b->start_tick, .desc_len = (u32)strlen(b->desc), .desc = (const u8 *)b->desc };
    memset(&G.w, 0, sizeof G.w);
    G.won = replay_begin(&G.w, &h, G.wf);
    if (!G.won) fclose(G.wf), G.wf = NULL;
}

static int SDLCALL writer_main(void *u)
{
    (void)u;
    SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
    Cmd *mine = NULL;
    s32 cap = 0;
    for (;;) {
        SDL_LockMutex(G.mu);
        while (!G.nq && !G.quit) SDL_WaitCondition(G.cv, G.mu);
        if (!G.nq && G.quit) {
            SDL_UnlockMutex(G.mu);
            break;
        }
        Cmd *q = G.q;   // (swap the queues: the sim thread pushes into the other one meanwhile)
        s32 n = G.nq, qcap = G.capq;
        G.q = mine, G.capq = cap, G.nq = 0;
        SDL_UnlockMutex(G.mu);
        for (s32 i = 0; i < n; i++) {
            Cmd *c = &q[i];
            switch (c->kind) {
            case C_BEGIN: {
                Begin *b = c->p;
                rec_open(b);
                free(b->setup);
                free(b);
                break;
            }
            case C_TICK:
                if (G.won) {
                    replay_tick(&G.w, c->tick, c->sum, c->in, SESSION_MAX_PLAYERS);
                    if (G.w.failed) {
                        SDL_Log("notes: recording ended at tick %llu (a gap)", (unsigned long long)c->tick);
                        rec_close();
                    }
                }
                break;
            case C_END: rec_close(); break;
            case C_MARKER: {
                NoteMeta *m = c->p;
                char p[1100];
                snprintf(p, sizeof p, "%s/match.smrep.markers", m->dir);
                FILE *f = fopen(p, "a");
                if (f) fprintf(f, "%u %llu\n", c->n, (unsigned long long)c->tick), fclose(f);
                free(m);
                break;
            }
            case C_PLACE: {   // a place command's line (the open recording's): replayed after the same tick
                char p[1100];
                snprintf(p, sizeof p, "%s/match.smrep.places", G.wdir);
                FILE *f = G.won ? fopen(p, "a") : NULL;
                if (f) fputs((const char *)c->p, f), fclose(f);
                free(c->p);
                break;
            }
            case C_MIC_START: mic_start(); break;
            case C_MIC_STOP: mic_stop(c->p); break;
            default: break;
            }
        }
        mine = q, cap = qcap;
    }
    rec_close();
    free(mine);
    return 0;
}

// --- the transcription thread ----------------------------------------------------------------------

static void notes_rewrite(const char *dir)
{
    char p[1100], tmp[1100];
    snprintf(p, sizeof p, "%s/notes.jsonl", dir);
    snprintf(tmp, sizeof tmp, "%s/notes.jsonl.tmp", dir);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    for (s32 i = 0; i < G.nrecs; i++) {
        const NoteRec *r = &G.recs[i];
        if (strcmp(r->dir, dir)) continue;
        fprintf(f, "{\"n\":%u,\"tick\":%llu,\"tick_release\":%llu,\"match_tick\":%llu,\"match_tick_release\":%llu,%s\"wall\":", r->n,
                (unsigned long long)r->tick, (unsigned long long)r->tick_rel, (unsigned long long)r->mtick, (unsigned long long)r->mtick_rel,
                r->after ? "\"after_match\":true," : "");
        json_str(f, r->wall);
        fprintf(f, ",\"clip\":\"note_%03u.wav\",\"seconds\":%.2f,\"status\":\"%s\",\"transcript\":", r->n, r->seconds, r->status);
        json_str(f, r->text ? r->text : "");
        if (r->err[0]) fputs(",\"error\":", f), json_str(f, r->err);
        if (r->took_s > 0) fprintf(f, ",\"transcribe_s\":%.2f", r->took_s);
        fprintf(f, ",\"players\":%s}\n", r->players[0] ? r->players : "[]");
    }
    if (fclose(f) == 0) rename(tmp, p);
}

static void hud_result(u32 n, const char *text, bool ok)
{
    SDL_LockMutex(G.rmu);
    snprintf(G.res, sizeof G.res, "%s", text);
    G.res_n = n, G.res_ok = ok, G.res_new = true;
    SDL_UnlockMutex(G.rmu);
}

// whisper-cli on the clip at low priority (nice 10, two CPU threads, no GPU: the game keeps its cores and its GPU),
// the text into a sidecar .txt read back and removed. False with a reason.
static bool transcribe(const char *wav, const char *base, char **text, char *err, size_t errlen)
{
#ifdef _WIN32
    (void)wav, (void)base, (void)text;
    snprintf(err, errlen, "transcription isn't built for Windows");
    return false;
#else
    if (!G.model[0]) return snprintf(err, errlen, "no whisper model (put ggml-small.en.bin or ggml-base.en.bin in <cache>/whisper, or set $SM_WHISPER_MODEL)"), false;
    const char *argv[] = { "nice", "-n", "10", G.whisper, "-m", G.model, "-t", "2", "-ng", "-nt", "-np", "-l", "en", "-otxt", "-of", base, "-f", wav, NULL };
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    pid_t pid;
    int rc = posix_spawnp(&pid, "nice", &fa, NULL, (char *const *)argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    if (rc != 0) return snprintf(err, errlen, "couldn't start %s (%s)", G.whisper, strerror(rc)), false;
    int st = 0;
    while (waitpid(pid, &st, 0) < 0) {}
    if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) return snprintf(err, errlen, "%s failed (status %d)", G.whisper, st), false;
    char p[1100];
    snprintf(p, sizeof p, "%s.txt", base);
    FILE *f = fopen(p, "rb");
    if (!f) return snprintf(err, errlen, "%s wrote no text", G.whisper), false;
    char buf[8192];
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    remove(p);
    buf[n] = 0;
    for (size_t i = 0; i < n; i++)   // one line, trimmed
        if (buf[i] == '\n' || buf[i] == '\r') buf[i] = ' ';
    char *s = buf;
    while (*s == ' ') s++;
    for (size_t k = strlen(s); k && s[k - 1] == ' '; k--) s[k - 1] = 0;
    *text = strdup(s);
    return true;
#endif
}

static int SDLCALL trans_main(void *u)
{
    (void)u;
    SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
    for (;;) {
        SDL_LockMutex(G.tmu);
        while (!G.njobs && !G.tquit) SDL_WaitCondition(G.tcv, G.tmu);
        if (!G.njobs) {
            SDL_UnlockMutex(G.tmu);
            break;
        }
        NoteMeta *m = G.jobs[0];
        memmove(G.jobs, G.jobs + 1, (size_t)(--G.njobs) * sizeof *G.jobs);
        G.tbusy = true;
        SDL_UnlockMutex(G.tmu);
        if (G.nrecs == G.caprecs) {
            s32 cap = G.caprecs ? G.caprecs * 2 : 32;
            NoteRec *r = realloc(G.recs, (size_t)cap * sizeof *r);
            if (r) G.recs = r, G.caprecs = cap;
        }
        if (G.nrecs < G.caprecs) {
            NoteRec *r = &G.recs[G.nrecs++];
            memset(r, 0, sizeof *r);
            snprintf(r->dir, sizeof r->dir, "%s", m->dir);
            r->n = m->n, r->tick = m->tick, r->tick_rel = m->tick_rel, r->mtick = m->mtick, r->mtick_rel = m->mtick_rel, r->after = m->after;
            snprintf(r->wall, sizeof r->wall, "%s", m->wall);
            snprintf(r->players, sizeof r->players, "%s", m->players);
            r->seconds = (double)m->npcm / NOTES_RATE;
            snprintf(r->status, sizeof r->status, "transcribing");
            char wav[1100], base[1100];
            snprintf(wav, sizeof wav, "%s/note_%03u.wav", m->dir, m->n);
            snprintf(base, sizeof base, "%s/note_%03u", m->dir, m->n);
            SDL_CreateDirectory(m->dir);
            wav_write(wav, m->pcm, m->npcm);
            notes_rewrite(m->dir);   // (the note is on disk before the transcript: kept if that fails)
            const u64 t0 = SDL_GetTicksNS();
            char *text = NULL, err[160] = "";
            // A silent clip (every sample near zero) is not sent to whisper, which makes up a word for silence ("you"): on macOS
            // the microphone gives zeros, not an error, when the app it was started from has no microphone permission.
            s32 peak = 0;
            for (u32 i = 0; i < m->npcm; i++) {
                const s32 v = m->pcm[i] < 0 ? -(s32)m->pcm[i] : m->pcm[i];
                if (v > peak) peak = v;
            }
            const bool silent = m->npcm && peak < NOTES_SILENT_PEAK;
            if (silent) {
                snprintf(r->status, sizeof r->status, "silent");
                SDL_Log("notes: note %u is silent (peak %d of 32767): no sound reached the app. On macOS, allow the microphone for the app "
                        "you started smashengine from (System Settings > Privacy & Security > Microphone), then restart it", m->n, (int)peak);
            }
            const bool ok = !m->npcm ? (snprintf(err, sizeof err, "no audio captured"), false)
                          : silent   ? (snprintf(err, sizeof err, "no sound: check the microphone permission"), false)
                                     : transcribe(wav, base, &text, err, sizeof err);
            r = &G.recs[G.nrecs - 1];
            r->took_s = (double)(SDL_GetTicksNS() - t0) * 1e-9;
            r->text = text;
            snprintf(r->status, sizeof r->status, "%s", ok ? "done" : silent ? "silent" : "failed");
            snprintf(r->err, sizeof r->err, "%s", err);
            notes_rewrite(m->dir);
            SDL_Log("notes: note %u (%.1f s of audio) %s in %.2f s: %s", m->n, r->seconds, ok ? "transcribed" : "not transcribed", r->took_s,
                    ok ? text : err);
            hud_result(m->n, ok ? text : err, ok);
        }
        free(m->pcm);
        free(m);
        SDL_LockMutex(G.tmu);
        G.tbusy = false;
        SDL_SignalCondition(G.tcv);
        SDL_UnlockMutex(G.tmu);
    }
    return 0;
}

// --- setup ---------------------------------------------------------------------------------------

static bool file_exists(const char *p)
{
    struct stat st;
    return p && p[0] && stat(p, &st) == 0;
}

void notes_init(const NotesConfig *c)
{
    if (G.init) return;
    memset(&G, 0, sizeof G);
    G.init = true;
    const char *env = SDL_getenv("SM_NOTES");
    G.on = !(env && (!strcmp(env, "off") || !strcmp(env, "0")));
    const char *dir = c && c->dir ? c->dir : SDL_getenv("SM_NOTES_DIR");
    if (dir && dir[0]) snprintf(G.root, sizeof G.root, "%s", dir);
    else if (!sm_cache_path(G.root, sizeof G.root, "playtest_notes")) G.on = false;
    if (!G.on) {
        SDL_Log("notes: off (%s)", env ? "$SM_NOTES" : "no cache folder");
        return;
    }
    G.state_n = fsession_state_size();
    for (s32 i = 0; i < NOTES_POOL; i++) {
        G.pool[i] = malloc(G.state_n);
        if (G.pool[i]) memset(G.pool[i], 0, G.state_n);   // (touched now: the match's first copy faults no pages in)
    }
    G.cap = calloc(NOTES_CAP_SAMPLES, sizeof *G.cap);
    if (c && c->wav) {   // the mic's stand-in, as 16 kHz mono 16-bit
        snprintf(G.wav_path, sizeof G.wav_path, "%s", c->wav);
        SDL_AudioSpec spec;
        u8 *buf = NULL, *out = NULL;
        u32 len = 0;
        int outlen = 0;
        const SDL_AudioSpec want = { SDL_AUDIO_S16, 1, NOTES_RATE };
        if (SDL_LoadWAV(c->wav, &spec, &buf, &len) && SDL_ConvertAudioSamples(&spec, buf, (int)len, &want, &out, &outlen)) {
            G.wav = (s16 *)out, G.nwav = (u32)outlen / 2u;
            SDL_Log("notes: --note-wav %s stands in for the microphone (%.1f s)", c->wav, (double)G.nwav / NOTES_RATE);
        } else {
            SDL_Log("notes: --note-wav %s: %s", c->wav, SDL_GetError());
        }
        SDL_free(buf);
    }
    // whisper.cpp: $SM_WHISPER_CLI or Homebrew's, then PATH; the model $SM_WHISPER_MODEL or <cache>/whisper's small.en, base.en
    const char *wc = SDL_getenv("SM_WHISPER_CLI");
    const char *cands[] = { wc, "/opt/homebrew/bin/whisper-cli", "/usr/local/bin/whisper-cli" };
    snprintf(G.whisper, sizeof G.whisper, "whisper-cli");
    for (size_t i = 0; i < sizeof cands / sizeof cands[0]; i++)
        if (file_exists(cands[i])) {
            snprintf(G.whisper, sizeof G.whisper, "%s", cands[i]);
            break;
        }
    const char *wm = SDL_getenv("SM_WHISPER_MODEL");
    if (file_exists(wm)) snprintf(G.model, sizeof G.model, "%s", wm);
    else {
        const char *names[] = { "whisper/ggml-small.en.bin", "whisper/ggml-base.en.bin" };
        for (size_t i = 0; i < 2 && !G.model[0]; i++) {
            char p[1024];
            if (sm_cache_path(p, sizeof p, names[i]) && file_exists(p)) snprintf(G.model, sizeof G.model, "%s", p);
        }
    }
    G.mu = SDL_CreateMutex(), G.cv = SDL_CreateCondition();
    G.tmu = SDL_CreateMutex(), G.tcv = SDL_CreateCondition();
    G.rmu = SDL_CreateMutex();
    G.writer = SDL_CreateThread(writer_main, "notes-writer", NULL);
    G.trans = SDL_CreateThread(trans_main, "notes-transcribe", NULL);
    SDL_Log("notes: every match recorded into %s; push-to-talk notes transcribed by %s (%s); state %zu bytes", G.root, G.whisper,
            G.model[0] ? G.model : "NO MODEL: notes keep their audio only", G.state_n);
}

bool notes_on(void) { return G.on; }

void notes_shutdown(void)
{
    if (!G.init || !G.on) return;
    notes_session_end();
    if (G.key_note) notes_key(false, NULL);
    // the queued writes first, then the transcriptions (at most a minute: whisper on a long clip)
    SDL_LockMutex(G.mu);
    G.quit = true;
    SDL_SignalCondition(G.cv);
    SDL_UnlockMutex(G.mu);
    SDL_WaitThread(G.writer, NULL);
    G.writer = NULL;
    const u64 t0 = SDL_GetTicksNS();
    SDL_LockMutex(G.tmu);
    if (G.njobs || G.tbusy) SDL_Log("notes: waiting for %d transcription(s) before quitting", (int)G.njobs + (G.tbusy ? 1 : 0));
    while ((G.njobs || G.tbusy) && SDL_GetTicksNS() - t0 < 60000000000ull) SDL_WaitConditionTimeout(G.tcv, G.tmu, 500);
    G.tquit = true;
    const bool stuck = G.njobs || G.tbusy;
    SDL_SignalCondition(G.tcv);
    SDL_UnlockMutex(G.tmu);
    if (stuck) SDL_DetachThread(G.trans);   // (a hung whisper: the process exits around it)
    else SDL_WaitThread(G.trans, NULL);
    G.trans = NULL;
    if (G.mic) SDL_DestroyAudioStream(G.mic);
    G.mic = NULL;
    G.on = false;
}

// --- the match -----------------------------------------------------------------------------------

bool notes_starts(const FSession *s, u32 phase_before, u32 match_before)
{
    if (!G.init) return false;
    return s->st.phase == SESSION_MATCH && (phase_before != SESSION_MATCH || s->st.match_count != match_before);
}

static void name_part(char *out, size_t n, const char *s)
{
    size_t k = 0;
    for (; s && *s && k + 1 < n && k < 16; s++) {
        char ch = *s;
        if (ch >= 'A' && ch <= 'Z') ch = (char)(ch - 'A' + 'a');
        if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')) out[k++] = ch;
    }
    out[k] = 0;
}

static void players_track(const FSession *s, bool reset);   // (the push-to-talk section below)

void notes_begin(const FSession *s, const NotesMeta *m)
{
    const u64 now = SDL_GetTicksNS();
    event("match start", now);
    G.in_match = true;
    if (!G.on) return;
    if (G.rec_on) notes_session_end();
    const MatchDesc *d = &s->st.desc;
    const SessionContent *c = s->content;
    // the folder: <date>_<time>_<game>_<fighters>
    SDL_Time t = 0;
    SDL_DateTime dt;
    memset(&dt, 0, sizeof dt);
    SDL_GetCurrentTime(&t);
    SDL_TimeToDateTime(t, &dt, true);
    s32 game = -1;
    char fighters[160] = "";
    for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++) {
        const MatchSlot *sl = &d->slot[p];
        if (!sl->active) continue;
        game = game < 0 ? sl->game : game == sl->game ? game : MGAME_COUNT;
        char part[24];
        name_part(part, sizeof part, session_slot_label(c, sl));
        size_t k = strlen(fighters);
        snprintf(fighters + k, sizeof fighters - k, "%s%s", k ? "-" : "", part[0] ? part : "x");
    }
    char name[256];
    snprintf(name, sizeof name, "%04d-%02d-%02d_%02d%02d%02d_%s_%s", dt.year, dt.month, dt.day, dt.hour, dt.minute, dt.second,
             game >= 0 && game < MGAME_COUNT ? kGame[game] : "mixed", fighters[0] ? fighters : "nobody");
    if (!strncmp(name, G.last_name, sizeof G.last_name)) {   // (a restarted match in the same second)
        size_t k = strlen(name);
        snprintf(name + k, sizeof name - k, "_%u", s->st.match_count);
    } else {
        snprintf(G.last_name, sizeof G.last_name, "%s", name);
    }
    Begin *b = calloc(1, sizeof *b);
    if (!b) return;
    snprintf(b->dir, sizeof b->dir, "%s/%s", G.root, name);
    b->seed = m ? m->seed : 0, b->assets_hash = m ? m->assets_hash : 0;
    b->tick0 = fsession_checksum(s);
    b->start_tick = s->st.tick;
    b->md = *d;
    b->snap = -1;
    for (s32 i = 0; i < NOTES_POOL; i++)
        if (G.pool[i] && SDL_CompareAndSwapAtomicInt(&G.pool_busy[i], 0, 1)) {
            fsession_save(s, G.pool[i]);
            b->snap = i;
            break;
        }
    // the descriptor (playtest.h's local one: --replay reads kind=match and loads the snapshot) and setup.json
    const s32 si = d->stage;
    const char *stage = c && si >= 0 && si < c->nstages ? c->stages[si].label : "";
    s32 k = snprintf(b->desc, sizeof b->desc, PT_DESC_MAGIC "kind=match\nstart_tick=%llu\nmatch_count=%u\nstage=%d\nstage_game=%d\n",
                     (unsigned long long)b->start_tick, s->st.match_count, (int)si, (int)d->stage_game);
    char *js = malloc(8192);
    if (js) {
        char esc[160];
        json_esc(esc, sizeof esc, stage);
        s32 j = snprintf(js, 8192,
                         "{\n  \"build_id\": \"%016llx\",\n  \"git_rev\": \"%s\",\n  \"when\": \"%04d-%02d-%02d %02d:%02d:%02d\",\n  \"seed\": %llu,\n  \"desc_seed\": %u,\n"
                         "  \"content_hash\": \"%016llx\",\n  \"assets_hash\": \"%016llx\",\n  \"start_tick\": %llu,\n  \"match_count\": %u,\n"
                         "  \"stage\": {\"game\": \"%s\", \"index\": %d, \"label\": \"%s\"},\n  \"stocks\": %u,\n  \"tiebreak\": %u,\n"
                         "  \"xg\": [%u, %u, %u, %u],\n  \"split\": %u,\n  \"players\": [",
                         (unsigned long long)NETPLAY_BUILD_ID, applog_git_rev(), dt.year, dt.month, dt.day, dt.hour, dt.minute, dt.second,
                         (unsigned long long)b->seed, d->seed, (unsigned long long)(m ? m->content_hash : 0), (unsigned long long)b->assets_hash,
                         (unsigned long long)b->start_tick, s->st.match_count, d->stage_game < MGAME_COUNT ? kGame[d->stage_game] : "?", (int)si,
                         esc, d->stocks, d->tiebreak, d->xg[0], d->xg[1], d->xg[2], d->xg[3], d->split);
        s32 np = 0;
        for (s32 p = 0; p < SESSION_MAX_PLAYERS && j < 7800; p++) {
            const MatchSlot *sl = &d->slot[p];
            if (!sl->active) continue;
            json_esc(esc, sizeof esc, session_slot_label(c, sl));
            const s32 ri = c ? session_roster_find(c, sl->game, sl->kind) : -1;
            const char *cost = ri >= 0 ? session_costume_label(c, ri, sl->costume) : NULL;
            char cesc[96];
            json_esc(cesc, sizeof cesc, cost ? cost : "");
            j += snprintf(js + j, 8192 - (size_t)j,
                          "%s\n    {\"port\": %d, \"game\": \"%s\", \"fighter\": \"%s\", \"kind\": %d, \"costume\": %d, \"costume_label\": \"%s\", \"cpu\": %d}",
                          np++ ? "," : "", (int)p + 1, sl->game < MGAME_COUNT ? kGame[sl->game] : "?", esc, (int)sl->kind, (int)sl->costume, cesc,
                          mslot_cpu(sl) ? (int)(sl->flags >> 4) : 0);
            if (k < (s32)sizeof b->desc - 80)
                k += snprintf(b->desc + k, sizeof b->desc - (size_t)k, "p%d=%s:%s:%d\n", (int)p + 1, sl->game < MGAME_COUNT ? kGame[sl->game] : "?",
                              session_slot_label(c, sl), (int)sl->costume);
        }
        snprintf(js + j, 8192 - (size_t)j, "\n  ]\n}\n");
    }
    b->setup = js;
    snprintf(G.rec_dir, sizeof G.rec_dir, "%s", b->dir);
    snprintf(G.last_dir, sizeof G.last_dir, "%s", b->dir);
    G.rec_on = true;
    G.start_tick = G.last_tick = s->st.tick;
    G.next_tick = s->st.tick + 1;
    G.match_count = s->st.match_count;
    G.note_n = 0;
    players_track(s, true);
    Cmd cmd = { .kind = C_BEGIN, .p = b };
    push(&cmd);
    SDL_Log("notes: recording this match into %s (from tick %llu%s; %.0f us on this thread)", b->dir, (unsigned long long)b->start_tick,
            b->snap < 0 ? "; no snapshot buffer free" : "", (double)(SDL_GetTicksNS() - now) * 1e-3);
}

void notes_tick(const FSession *s, const PadFrame *in)
{
    if (!G.rec_on) {
        if (G.in_match && s->st.phase != SESSION_MATCH) G.in_match = false, event("match end", SDL_GetTicksNS());   // (off: measured all the same)
        return;
    }
    if (s->st.tick != G.next_tick || s->st.match_count != G.match_count) {   // a rewind (F2) or another match: the line ends
        SDL_Log("notes: recording ended at tick %llu (%s)", (unsigned long long)G.last_tick, s->st.match_count != G.match_count ? "another match" : "a rewind");
        notes_session_end();
        return;
    }
    Cmd c = { .kind = C_TICK, .tick = s->st.tick, .sum = fsession_checksum(s) };
    memcpy(c.in, in, sizeof c.in);
    push(&c);
    if (s->st.phase == SESSION_MATCH) players_track(s, false);
    G.last_tick = s->st.tick;
    G.next_tick = s->st.tick + 1;
    if (s->st.phase != SESSION_MATCH) {   // the results, or the pause menu's quit: closed on the writer, not waited for
        SDL_Log("notes: the match ended at tick %llu (%s): %llu ticks recorded", (unsigned long long)s->st.tick,
                s->st.phase == SESSION_RESULTS ? "results" : s->st.phase == SESSION_CSS ? "quit to the select screen" : "left the match",
                (unsigned long long)(s->st.tick - G.start_tick));
        notes_session_end();
    }
}

void notes_place(const FSession *s, s32 port, f32 x, f32 y, s32 facing)
{
    if (!G.rec_on || !s || s->st.tick != G.last_tick) return;   // (between two recorded ticks only)
    char *line = malloc(96);
    if (!line) return;
    snprintf(line, 96, "%llu %d %.9g %.9g %d\n", (unsigned long long)s->st.tick, (int)port, (double)x, (double)y, (int)facing);
    Cmd c = { .kind = C_PLACE, .tick = s->st.tick, .p = line };
    push(&c);
}

void notes_session_end(void)
{
    if (!G.rec_on) return;
    G.rec_on = false, G.in_match = false;
    event("match end", SDL_GetTicksNS());
    Cmd c = { .kind = C_END };
    push(&c);
}

// --- push-to-talk ----------------------------------------------------------------------------------

// The player's active body (after a form swap, Pokemon Trainer's Squirtle say, the picked fighter's body is dormant); else,
// a match without registered bodies, the port's leader. NULL: none in play.
static const Entity *player_fighter(const World *w, s32 p)
{
    const Entity *e = p < SM_MAX_PORTS ? player_active_c(w, p) : NULL;
    if (e && e->kind != SM_KIND_FIGHTER) e = NULL;
    for (s32 i = 0; !e && i < w->nentities; i++)
        if (w->entities[i].kind == SM_KIND_FIGHTER && w->entities[i].fighter.port == p && w->entities[i].fighter.role == 0) e = &w->entities[i];
    return e;
}

// Each recorded tick: a player whose state changed keeps the one it left (its id, name and the tick it ended).
static void players_track(const FSession *s, bool reset)
{
    const World *w = &s->sim.world;
    for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++) {
        PlayerState *t = &G.pst[p];
        if (reset) memset(t, 0, sizeof *t), t->ent = -1;
        const Entity *e = s->st.desc.slot[p].active ? player_fighter(w, p) : NULL;
        if (!e) continue;
        s32 ent = (s32)(e - w->entities), id = hud_state_id(e);
        if (ent == t->ent && id == t->id) continue;
        if (t->ent >= 0) {
            t->head = (t->head + 1) % NOTES_RECENT, t->n += t->n < NOTES_RECENT;
            t->recent[t->head].id = t->id, t->recent[t->head].end = s->st.tick;
            memcpy(t->recent[t->head].name, t->name, sizeof t->name);
        }
        char buf[24];
        snprintf(t->name, sizeof t->name, "%s", hud_state_name(w, e, buf, sizeof buf));
        t->ent = ent, t->id = id;
    }
}

static void players_json(const FSession *s, char *out, size_t n)
{
    size_t k = (size_t)snprintf(out, n, "[");
    const World *w = &s->sim.world;
    s32 np = 0;
    for (s32 p = 0; p < SESSION_MAX_PLAYERS && k + 700 < n; p++) {
        const MatchSlot *sl = &s->st.desc.slot[p];
        if (!sl->active) continue;
        const Entity *e = player_fighter(w, p);
        char esc[96];
        json_esc(esc, sizeof esc, session_slot_label(s->content, sl));
        k += (size_t)snprintf(out + k, n - k, "%s{\"port\":%d,\"fighter\":\"%s\",\"stocks\":%d", np++ ? "," : "", (int)p + 1, esc,
                              p < SM_MAX_PORTS ? (int)w->rules.stocks[p] : 0);
        if (e) {
            if (e->fighter.role != SM_BODY_LEADER && entity_char(w, e) && entity_char(w, e)->name) {   // (the body in play, by the game's own name)
                json_esc(esc, sizeof esc, entity_char(w, e)->name);
                k += (size_t)snprintf(out + k, n - k, ",\"body\":\"%s\"", esc);
            }
            // the state as the HUD's labels show it: the game's status for the games whose statuses are code (Brawl, Smash 4,
            // Ultimate), else the native state id; its name from the game's names table
            char id[24];
            json_esc(esc, sizeof esc, hud_state_name(w, e, id, sizeof id));
            // (a number that isn't finite is written null: JSON has no NaN, and a fighter at NaN, as one built from bad data was in
            // the 2026-12-28 playtest, made the whole line unreadable)
            char num[3][24];
            const f32 v[3] = { e->fighter.percent, e->posture.pos.x, e->posture.pos.y };
            for (int j = 0; j < 3; j++)
                if (isfinite(v[j])) snprintf(num[j], sizeof num[j], "%.1f", (double)v[j]);
                else snprintf(num[j], sizeof num[j], "null");
            k += (size_t)snprintf(out + k, n - k, ",\"percent\":%s,\"x\":%s,\"y\":%s,\"state\":%d,\"state_name\":\"%s\",\"state_frame\":%u",
                                  num[0], num[1], num[2], (int)hud_state_id(e), esc, e->sm.frame);
            // the states before it, newest first: [id, name, ticks since it ended] (while the match records)
            const PlayerState *t = &G.pst[p];
            if (G.rec_on && t->n) {
                k += (size_t)snprintf(out + k, n - k, ",\"recent\":[");
                for (u32 i = 0; i < t->n && k + 80 < n; i++) {
                    u32 r = (t->head + NOTES_RECENT - i) % NOTES_RECENT;
                    json_esc(esc, sizeof esc, t->recent[r].name);
                    k += (size_t)snprintf(out + k, n - k, "%s[%d,\"%s\",%llu]", i ? "," : "", (int)t->recent[r].id, esc,
                                          (unsigned long long)(s->st.tick >= t->recent[r].end ? s->st.tick - t->recent[r].end : 0));
                }
                k += (size_t)snprintf(out + k, n - k, "]");
            }
        }
        k += (size_t)snprintf(out + k, n - k, "}");
    }
    snprintf(out + k, n - k, "]");
}

void notes_key(bool down, const FSession *s)
{
    const u64 now = SDL_GetTicksNS();
    if (!G.on) {   // (off: the frame times around the key are still measured, for comparison)
        if (G.init && down != G.key) G.key = down, event(down ? "note press" : "note release", now);
        return;
    }
    if (down) {
        if (G.key) return;
        G.key = true;
        const char *dir = G.rec_on ? G.rec_dir : G.last_dir;
        if (!dir[0] || !s) {
            snprintf(G.hud_saved, sizeof G.hud_saved, "NOTE: NO MATCH YET");
            G.hud_ok = false, G.saved_until_ns = now + 2000000000ull;
            return;
        }
        NoteMeta *m = calloc(1, sizeof *m);
        if (!m) return;
        snprintf(m->dir, sizeof m->dir, "%s", dir);
        m->n = ++G.note_n;
        m->tick = s->st.tick;
        m->mtick = s->st.tick >= G.start_tick ? s->st.tick - G.start_tick : 0;
        m->after = !G.rec_on;
        SDL_Time t = 0;
        SDL_DateTime dt;
        SDL_GetCurrentTime(&t);
        if (SDL_TimeToDateTime(t, &dt, true))
            snprintf(m->wall, sizeof m->wall, "%04d-%02d-%02dT%02d:%02d:%02d", dt.year, dt.month, dt.day, dt.hour, dt.minute, dt.second);
        if (s->st.phase == SESSION_MATCH) players_json(s, m->players, sizeof m->players);
        G.press = m, G.key_note = true, G.press_ns = now, G.press_tick = s->st.tick, G.press_n = m->n;
        NoteMeta *mk = malloc(sizeof *mk);   // the marker (the --replay path's): note n at its press tick
        if (mk) {
            memcpy(mk, m, sizeof *mk);
            Cmd c = { .kind = C_MARKER, .n = m->n, .tick = m->tick, .p = mk };
            push(&c);
        }
        Cmd c = { .kind = C_MIC_START };
        push(&c);
        event("note press", now);
        SDL_Log("notes: note %u at tick %llu (match tick %llu)%s", m->n, (unsigned long long)m->tick, (unsigned long long)m->mtick,
                m->after ? " (after the match: attached to it)" : "");
        return;
    }
    if (!G.key) return;
    G.key = false;
    if (!G.key_note) return;
    G.key_note = false;
    NoteMeta *m = G.press;
    G.press = NULL;
    m->tick_rel = s ? s->st.tick : m->tick;
    m->mtick_rel = m->tick_rel >= G.start_tick ? m->tick_rel - G.start_tick : 0;
    Cmd c = { .kind = C_MIC_STOP, .p = m };
    push(&c);
    G.pending++;
    snprintf(G.hud_saved, sizeof G.hud_saved, "NOTE %u SAVED  TRANSCRIBING", m->n);
    G.hud_ok = true, G.saved_until_ns = now + 30000000000ull;
    event("note release", now);
    SDL_Log("notes: note %u released at tick %llu (%.1f s held)", m->n, (unsigned long long)m->tick_rel, (double)(now - G.press_ns) * 1e-9);
}

// --- the frame times and the HUD -------------------------------------------------------------------

void notes_frame(u64 frame_ns, u64 now_ns)
{
    if (!G.init) return;
    G.ft[G.nft % 2048].t = now_ns, G.ft[G.nft % 2048].ns = frame_ns;
    G.nft++;
    for (s32 i = 0; i < G.nev;) {   // 1.5 s after an event: its window's worst frame against the 3 s before it
        const u64 t = G.ev[i].t;
        if (now_ns < t + 1500000000ull) {
            i++;
            continue;
        }
        u64 worst = 0, before = 0, sum = 0;
        u32 nin = 0, nb = 0;
        for (u32 k = 0; k < 2048 && k < G.nft; k++) {
            const u64 ft = G.ft[(G.nft - 1 - k) % 2048].t, ns = G.ft[(G.nft - 1 - k) % 2048].ns;
            if (ft + 500000000ull >= t && ft <= t + 1500000000ull) nin++, sum += ns, worst = ns > worst ? ns : worst;
            else if (ft + 3500000000ull >= t && ft + 500000000ull < t) nb++, before = ns > before ? ns : before;
        }
        SDL_Log("notes: frame time around the %s: worst %.2f ms, mean %.2f ms over %u frames (the 3 s before: worst %.2f ms over %u)%s",
                G.ev[i].what, (double)worst * 1e-6, nin ? (double)sum * 1e-6 / nin : 0.0, nin, (double)before * 1e-6, nb, G.on ? "" : " [notes off]");
        memmove(&G.ev[i], &G.ev[i + 1], (size_t)(G.nev - i - 1) * sizeof G.ev[0]);
        G.nev--;
    }
    if (!G.on) return;
    SDL_LockMutex(G.rmu);
    if (G.res_new) {
        G.res_new = false;
        if (G.pending) G.pending--;
        snprintf(G.hud_text, sizeof G.hud_text, "NOTE %u: %s", G.res_n, G.res);
        for (char *p = G.hud_text; *p; p++)
            if (*p >= 'a' && *p <= 'z') *p = (char)(*p - 'a' + 'A');
        G.hud_ok = G.res_ok;
        G.text_until_ns = now_ns + (G.res_ok ? 10000000000ull : 15000000000ull);   // (long enough to read and check it)
        if (!G.pending) G.saved_until_ns = 0;
        event("transcript", now_ns);
    }
    SDL_UnlockMutex(G.rmu);
}

void notes_hud_draw(UiDrawList *dl, f32 x0, f32 y0, f32 x1, f32 y1, u64 now_ns)
{
    (void)y0, (void)x1;
    if (!G.on) return;
    const f32 th = 3.2F;
    f32 y = y1 - 6.0F;
    char buf[96];
    if (G.key_note) {
        snprintf(buf, sizeof buf, "REC NOTE %u  %.1f S", G.press_n, (double)(now_ns - G.press_ns) * 1e-9);
        const f32 w = uidl_text_w(buf, 4.0F);
        uidl_rect(dl, x0 + 2.0F, y - 1.0F, w + 7.0F, 6.0F, ui_rgba(60, 8, 8, 220));
        uidl_rect(dl, x0 + 3.0F, y + 0.5F, 3.0F, 3.0F, (now_ns / 400000000ull) & 1u ? ui_rgba(255, 60, 60, 255) : ui_rgba(150, 30, 30, 255));
        uidl_text(dl, x0 + 7.5F, y, 4.0F, ui_rgba(255, 220, 220, 255), buf);
        y -= 7.0F;
    } else if (now_ns < G.saved_until_ns) {
        const f32 w = uidl_text_w(G.hud_saved, th);
        uidl_rect(dl, x0 + 2.0F, y - 0.8F, w + 3.0F, th + 1.6F, ui_rgba(10, 10, 16, 190));
        uidl_text(dl, x0 + 3.5F, y, th, G.hud_ok ? ui_rgba(120, 230, 140, 255) : ui_rgba(255, 190, 90, 255), G.hud_saved);
        y -= th + 2.4F;
    }
    if (now_ns < G.text_until_ns && G.hud_text[0]) {   // the transcript, up to three lines of 46 characters (a text command's room)
        const size_t len = strlen(G.hud_text);
        s32 lines = (s32)((len + 45) / 46);
        if (lines > 3) lines = 3;
        for (s32 l = lines - 1; l >= 0; l--) {
            char ln[48];
            snprintf(ln, sizeof ln, "%.46s", G.hud_text + (size_t)l * 46);
            if (l == 2 && len > 138) memcpy(ln + 43, "...", 4);
            const f32 w = uidl_text_w(ln, th);
            uidl_rect(dl, x0 + 2.0F, y - 0.8F, w + 3.0F, th + 1.6F, ui_rgba(10, 10, 16, 190));
            uidl_text(dl, x0 + 3.5F, y, th, G.hud_ok ? ui_rgba(230, 230, 240, 255) : ui_rgba(255, 190, 90, 255), ln);
            y -= th + 1.8F;
        }
    }
}

// --- replay ---------------------------------------------------------------------------------------

const char *notes_replay_path(const char *arg, char *out, size_t n)
{
    struct stat st;
    if (arg && stat(arg, &st) == 0 && S_ISDIR(st.st_mode)) {
        snprintf(out, n, "%s/match.smrep", arg);
        return out;
    }
    return arg;
}

static u8 *read_all(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    u8 *b = len > 0 ? malloc((size_t)len) : NULL;
    if (b && fread(b, 1, (size_t)len, f) != (size_t)len) free(b), b = NULL;
    fclose(f);
    *n = b ? (size_t)len : 0;
    return b;
}

bool notes_replay_load(const char *rec, MatchDesc *d, void **snap, char *err, size_t errlen)
{
    char dir[1024], p[1100];
    snprintf(dir, sizeof dir, "%s", rec);
    char *slash = strrchr(dir, '/');
    if (slash) *slash = 0;
    else snprintf(dir, sizeof dir, ".");
    size_t n = 0;
    snprintf(p, sizeof p, "%s/match.desc", dir);
    u8 *b = read_all(p, &n);
    if (!b || n != sizeof *d) {
        free(b);
        snprintf(err, errlen, "%s: %s", p, b ? "recorded by another build (its MatchDesc doesn't fit this one)" : "missing");
        return false;
    }
    memcpy(d, b, sizeof *d);
    free(b);
    snprintf(p, sizeof p, "%s/snapshot.bin", dir);
    b = read_all(p, &n);
    if (!b || n != fsession_state_size()) {
        free(b);
        snprintf(err, errlen, "%s: %s", p, b ? "recorded by another build (its state doesn't fit this one)" : "missing");
        return false;
    }
    *snap = b;
    return true;
}
#endif
