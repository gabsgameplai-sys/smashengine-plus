// au_mix.h — the shared software mixer (research/survey/audio.md §4.1): voices over decoded PCM,
// one music stream, buses with local volumes, and per-game plug-ins for what differs.
//
// Headless and single-threaded: au_mix_render fills a float buffer on the caller's thread. The
// frontend pushes that into one SDL3 audio stream (engine/frontend/app/audio.c, the push model;
// the device's thread mixes only while the main thread has given the audio up, au_own.h, so one
// thread at a time touches a mixer); tests render to memory or a WAV.
//
// Voices. A voice plays one AuPcm (16-bit, mono or interleaved stereo, any rate, optionally
// looping) with linear resampling at `pitch` x its rate. Level = vol x the envelope x the bus
// volume x master; pan is 0 (left) .. 1 (right), equal power for mono, balance for stereo.
// The envelope is what makes rollback inaudible:
//   - au_voice_release: fade to silence and free (a natural key-off: the game's own release time);
//   - au_voice_cancel:  the same in 2 ms (AU_CANCEL_FRAMES): a mispredicted sound (slosh audio.c);
//   - au_voice_duck:    a predicted stop, counted: while held the voice is silent but keeps its
//                       place, so an un-duck (the stop was mispredicted) resumes it in step.
// Positional pan: a voice with an owner entity and pos_weight > 0 adds pos_weight x the owner's
// screen x (-1 left edge .. +1 right edge, au_mix_set_entity_x, from the renderer's camera).
//
// Per-game plug-ins:
//   - AuPolicy: the voice limit and which voice gives way when full (priority, then age).
//   - tickers: a callback every `period` output frames, at an exact place in the stream (Melee's
//     .sem sound scripts run on the AX frame, 5 ms).
//
// Effects (aux buses, au_aux.h): a game that runs a reverb or a delay live on its sounds (Brawl's AX aux buses,
// an FMOD channel group) acquires a bus with the effect chain (au_aux_acquire: shared with an identical
// chain already running) and its voices send to it (au_voice_send right after au_voice_start: send k to a bus at
// a level), post-fader and panned like the dry path (vol x envelope x bus volume; the master applies to the bus's
// return). A voice made dry-off (au_voice_dry_off) plays only through its send 0 (an insert: the chain carries its
// dry signal). A bus runs while it is fed and
// for its tail after (au_aux_tail), then idles at no cost. aux_bypass plays every voice dry (the tools that extract
// a game's sounds as its data has them).
#pragma once
#include "au_aux.h"
#include "sm_types.h"

#define AU_RATE 48000
#define AU_MAX_VOICES 96
#define AU_CANCEL_FRAMES (AU_RATE / 500)   // 2 ms
#define AU_MAX_ENTITIES 64
#define AU_MAX_TICKERS 8   // one per game adapter that runs a sound engine, with room
#define AU_MUSIC_CHUNK 1024
#define AU_AUX_BUSES 6     // effect chains at once (Brawl's narrator uses 3)
#define AU_SENDS 3         // the buses a voice sends to (the Wii's AUX A, B, C)
#define AU_AUX_CHUNK 256   // frames a bus is rendered in

// Output safety (au_mix_render's last stage; nothing leaves the mixer without it):
//   - every gain, pan and pitch is range-checked where it's used (a voice or stream with a
//     non-finite or absurd value is refused or stopped, never rendered);
//   - non-finite samples become 0 (counted in `faults`);
//   - a peak limiter holds the output at or below AU_OUT_CEILING (instant attack, ~100 ms release);
//   - a runaway guard: output RMS above AU_GUARD_RMS for AU_GUARD_WINDOWS windows of
//     AU_GUARD_WINDOW frames (a stuck full-scale tone or noise: no game mix is that loud for that
//     long), or a DC offset above AU_GUARD_DC for as long, fades everything out in 50 ms and keeps
//     the output silent until au_mix_safety_reset (the app calls it when a match's audio starts);
//   - a 20 ms fade-in after init and every reset (no click from a hot first buffer);
//   - a final hard clamp to +-AU_OUT_CEILING.
#define AU_OUT_CEILING 0.891F               // -1 dBFS
#define AU_LIMIT_RELEASE_FRAMES (AU_RATE / 10)
#define AU_GUARD_WINDOW (AU_RATE / 10)      // 100 ms
#define AU_GUARD_WINDOWS 5                  // 500 ms
#define AU_GUARD_RMS 0.5F                   // -6 dBFS RMS
#define AU_GUARD_DC 0.25F
#define AU_SAFE_FADE_IN (AU_RATE / 50)      // 20 ms
#define AU_SAFE_FADE_OUT (AU_RATE / 20)     // 50 ms
#define AU_HOLD_FADE (AU_RATE / 200)        // 5 ms: a held voice's fade to silence (and back), so the pause doesn't click
#define AU_MIN_PITCH (1.0F / 16.0F)
#define AU_MAX_PITCH 16.0F
#define AU_MIN_SOURCE_RATE 1000u
#define AU_MAX_SOURCE_RATE 192000u

typedef enum AuBus { AU_BUS_SFX, AU_BUS_VOICE, AU_BUS_MUSIC, AU_BUS_COUNT } AuBus;

typedef struct AuPcm {
    const s16 *data;       // interleaved frames
    u32 frames;
    u32 rate;
    u8 channels;           // 1 or 2
    u8 loop;
    u32 loop_start;        // frame the loop restarts at (loop = 1)
} AuPcm;

// A pull source for music: fills `frames` interleaved stereo frames at its own rate, looping
// itself; returns the frames written (fewer: the stream ended).
typedef struct AuStream {
    void *user;
    u32 rate;
    u32 (*read)(void *user, s16 *out, u32 frames);
} AuStream;

typedef struct AuVoiceDesc {
    const AuPcm *pcm;
    f32 vol, pan, pitch;   // pan: 0 left .. 1 right, 0.5 the middle (a zeroed desc is hard LEFT: set it); pitch: a playback-rate multiplier (1 = the sample's own rate)
    AuBus bus;
    u8 priority;           // AuPolicy: higher stays
    s32 owner;             // entity, -1 none
    f32 pos_weight;        // positional pan (0 = none)
    u32 tag;               // the game adapter's (0: not a game adapter's voice, as the frontend's own: clicks, songs, stems)
    u8 label, element;     // au_label.h's AuLabel and AuElement (0: unlabelled): what the sound is, roughly; nothing in the mixer reads them
    u8 keep;               // the frontend's own voice over its own PCM (the night victory screen's song, the narrators' lines, a HUD clip):
                           // au_voice_kill_adapters leaves it, and it plays while the mixer's games_quiet refuses the others
} AuVoiceDesc;

typedef struct AuMixer AuMixer;
typedef struct AuPolicy {
    u32 max_voices;
    // The voice to replace for a new one of `priority` when max_voices are playing, -1 to refuse.
    s32 (*steal)(const AuMixer *m, u8 priority);
} AuPolicy;

typedef struct AuVoice {
    u32 handle;            // (generation << 8) | slot; 0 = never
    u8 active, releasing, ducks, bus;
    u8 priority;
    const AuPcm *pcm;
    f64 pos;               // source frame
    f32 step;              // source frames per output frame (rate / AU_RATE * pitch)
    f32 vol, pan, pitch;
    f32 gain;              // the presentation's own level on the voice (0..1, 1 at start; on_start may set it): apart from vol, which the adapter owns
    f32 rate;              // the presentation's own pitch on the voice (a playback-rate multiplier, 1 at start; on_start may set it, AU_MIN_PITCH ..
                           // AU_MAX_PITCH): it multiplies step as the voice renders, apart from pitch and step, which the adapter owns and may change
                           // while it plays (SSB64's and Melee's sequenced pitch bends). A weird theme's sfx_pitch (theme.toml [stage_mod]).
    u32 delay;             // output frames of silence before its first source frame (0 at start; on_start may set it: the presentation's retiming)
    u32 delay0;            // the delay it was given (delay counts down; the capture reads this)
    // a time envelope on the voice (the presentation's, 0 at start: none; on_start may set it): over its own audible frames, counted from
    // `shape_pos` (a later layer of one sound starts part-way into its sound's envelope), full level until `shape_hold`, then down to
    // silence at `shape_len` along (1 - x)^2, and the voice ends there. The rhythm fight's one compact hit sound (research/ui/rhythm_fight.md §13).
    u32 shape_pos, shape_hold, shape_len;
    f32 env, env_rate;     // envelope now, and its change per frame when fading
    f32 env_to;            // the envelope's target (0 or 1)
    s32 owner;
    f32 pos_weight;
    u32 tag;
    u8 label, element;     // AuVoiceDesc's (au_label.h)
    u8 keep;               // AuVoiceDesc's
    u8 bed;                // a stage's background bed on AU_BUS_MUSIC (0 at start; its adapter sets it): it also takes the music's
                           // loudness normalisation (music_norm, au_musnorm.h), so it stays where the game puts it under the music
    u8 held;               // held by au_voice_hold_games (the match paused): it fades to silence and stands where it is until let go
    f32 hold;              // the hold's gain (1 at start; down to 0 over AU_HOLD_FADE frames when held, back up when let go): at 0 it doesn't render
    u64 order;             // start order
    u8 aux[AU_SENDS], dry_off;
    f32 send[AU_SENDS];
} AuVoice;

typedef struct AuAuxBus {
    AuAux *fx;             // NULL: free
    AuAuxDesc desc;
    u32 refs;              // acquirers
    u32 tail, idle;        // its tail (frames), frames since it was last fed
    f32 buf[AU_AUX_CHUNK * 2];
} AuAuxBus;

struct AuMixer {
    AuVoice v[AU_MAX_VOICES];
    AuPolicy policy;
    f32 bus_vol[AU_BUS_COUNT], master;
    f32 ent_x[AU_MAX_ENTITIES];
    u8 ent_known[AU_MAX_ENTITIES];
    // music
    AuStream music;
    bool music_on;
    u32 music_gen;         // counts au_music_play calls: who started the music now playing can tell whether it is still theirs
    bool music_mute;       // the presentation silences the music for now (a UI theme's music plays instead): not rendered, not read
    f32 music_vol, music_env, music_env_to, music_env_rate;
    f64 music_pos;         // fractional position between music_buf[0] and [1]
    s16 music_buf[2][2];   // the last two source frames (linear resampling)
    s16 music_chunk[AU_MUSIC_CHUNK * 2];   // the source's last read
    u32 music_have, music_at;
    // the loudness normalisation's gain on the music (au_musnorm.h): local presentation, not reset by
    // au_music_play (whoever chose it sets it per track), eased linearly to music_norm_to
    f32 music_norm, music_norm_to, music_norm_step;
    // tickers
    struct { void (*fn)(void *user); void *user; u32 period, count; } ticker[AU_MAX_TICKERS];
    u32 nticker;
    u64 order, frames_rendered;
    u32 started, stolen, refused;   // counters
    // The games' sounds held off (the night victory screen: nothing the sim makes is heard there): while set, au_voice_start refuses
    // every voice not started with `keep` (the adapters', whatever starts them: an event, a stage's schedule, a sequencer's ticker),
    // counted in quiet_refused. Presentation only; the frontend sets it.
    bool games_quiet;
    u32 quiet_refused;
    // The games' sounds paused (the match's pause menu: au_voice_hold_games): the game voices playing stand still, silent, and resume from
    // the same frame at the resume; a new game voice (not `keep`, not on AU_BUS_MUSIC) is refused meanwhile, counted in hold_refused, and the
    // tickers (the adapters' sound scripts: SSB64's FGM, Melee's AX frames) don't run.
    bool games_hold;
    u32 hold_refused;
    // output safety (see AU_OUT_CEILING)
    f32 lim_gain;                   // the limiter's gain now (1 = untouched)
    f32 safe_gain, safe_to;         // the output fade: in after init/reset, out when tripped
    f64 guard_sq, guard_dc[2];      // this window's sum of squares and per-channel sums
    u32 guard_n, guard_hot, guard_dc_hot;
    bool tripped;                   // the runaway guard fired: silent until au_mix_safety_reset
    u32 faults, trips;              // non-finite samples/values seen; guard trips
    u64 limited_frames;             // frames the limiter reduced
    // capture (the rhythm studio's per-sound clips; offline bakes only): each voice's dry output, as it's mixed in, with the mixer's frame
    // position (frames_rendered) of its first frame
    void (*capture)(void *user, const AuVoice *v, const f32 *frames, u32 n, u64 at);
    void *capture_user;
    f32 cap_buf[2 * 512];
    // told of each voice as it starts (au_voice_start, before it first renders): the frontend's per-sound gain and delay. NULL: none.
    void (*on_start)(void *user, AuVoice *v);
    void *on_start_user;
    // effects (au_aux.h): the buses (heap chains; au_aux_release frees them)
    AuAuxBus *aux[AU_AUX_BUSES];
    bool aux_bypass;                // every voice dry, no bus fed (sysaudio's extraction)
};

void au_mix_init(AuMixer *m);
void au_mix_set_policy(AuMixer *m, const AuPolicy *p);   // NULL: the default (96, lowest priority)
void au_mix_add_ticker(AuMixer *m, u32 period_frames, void (*fn)(void *user), void *user);
void au_mix_remove_tickers(AuMixer *m, void *user);
void au_mix_set_entity_x(AuMixer *m, s32 entity, f32 x, bool known);
// Render `frames` interleaved stereo float frames: finite, within +-AU_OUT_CEILING (the safety stage).
void au_mix_render(AuMixer *m, f32 *out, u32 frames);
// Clear a runaway-guard trip and fade the output back in (a new match's audio starting).
void au_mix_safety_reset(AuMixer *m);

// Voices: a handle, 0 when the policy refused it.
u32 au_voice_start(AuMixer *m, const AuVoiceDesc *d);
AuVoice *au_voice_get(AuMixer *m, u32 handle);   // NULL once it ended
bool au_voice_alive(const AuMixer *m, u32 handle);
void au_voice_release(AuMixer *m, u32 handle, u32 fade_frames);
// A voice just started rises from silence over `frames` (a sound's own fade-in); call right after au_voice_start.
void au_voice_fade_in(AuMixer *m, u32 handle, u32 frames);
void au_voice_cancel(AuMixer *m, u32 handle);
void au_voice_duck(AuMixer *m, u32 handle, bool on);
void au_voice_stop_all(AuMixer *m);
// Every voice off at once, no fade (their PCM is about to be freed).
void au_voice_kill_all(AuMixer *m);
// Every voice but the ones started with `keep` (a game adapter going away: its PCM goes with it, the frontend's kept voices play on).
void au_voice_kill_adapters(AuMixer *m);
// Every voice but the ones started with `keep` fades out over `frames` (the games' sounds stopped, loops included, while the frontend's
// play on). Returns how many were playing.
u32 au_voice_release_adapters(AuMixer *m, u32 frames);
// The games' sounds paused (on) or going on (off): with on, every game voice playing (not started with `keep`, not on AU_BUS_MUSIC: the
// music and a stage's bed play on through a pause) started at or before `order` (the mixer's order: its voices before it) fades out in
// AU_HOLD_FADE and stands still, its loop where it was; new game voices are refused and the tickers wait until off, which fades the held
// ones back in from the same frame. Returns how many voices it held or let go.
u32 au_voice_hold_games(AuMixer *m, bool on, u64 order);
// A voice's aux send k (< AU_SENDS) to `bus` (au_aux_acquire's, 0 none) at `level` (0..1); with dry_off it plays only
// through send 0 (while that bus exists). Set before the voice first renders (right after au_voice_start).
void au_voice_send(AuMixer *m, u32 handle, u32 k, u8 bus, f32 level);
void au_voice_dry_off(AuMixer *m, u32 handle, bool off);

// Effects: a bus running chain `d` (1..AU_AUX_BUSES), shared with a bus already running the same chain; 0 when none
// is free or `d` is bad. Each acquire is paired with a release; the last one frees the bus (its tail cut).
u8 au_aux_acquire(AuMixer *m, const AuAuxDesc *d);
void au_aux_release(AuMixer *m, u8 bus);
// Every bus's tail silenced (the chains kept).
void au_aux_silence(AuMixer *m);

// Music: the stream plays until replaced or stopped (fade in frames).
void au_music_play(AuMixer *m, const AuStream *s, f32 vol, u32 fade_frames);
void au_music_stop(AuMixer *m, u32 fade_frames);
// The music's normalising gain (0..AU_MUSIC_NORM_MAX; 1 = as the game plays it), reached linearly over
// ramp_frames (0: at once). It multiplies the stream's own level and the music bus, and stays across tracks.
#define AU_MUSIC_NORM_MAX 8.0F
void au_music_set_norm(AuMixer *m, f32 gain, u32 ramp_frames);

// The default policy's steal: the lowest priority, the oldest among equals; -1 if all are higher.
s32 au_policy_lowest(const AuMixer *m, u8 priority);
