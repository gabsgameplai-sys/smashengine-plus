// au_game.h — a game's presentation adapter for the shared audio layer: what its sound events
// mean (research/survey/audio.md §4.1). The frontend routes each SimEvent to the adapter of its
// game (SimEvent.game); the fx queue (au_fx.h) decides when to spawn, cancel and finalize.
#pragma once
#include "au_fx.h"
#include "au_mix.h"

// The stage music an adapter plays now, for its loudness normalisation (au_musnorm.h). The adapter
// describes its track; the frontend measures it once (off the main thread, over a copy of `bytes`) and
// keeps the result in the import cache.
typedef struct AuMusicSource {
    const char *game;      // the import cache's directory for the game ("melee", "brawl", "sm4sh", "ultimate")
    const char *id;        // the track's id in its game (stable across runs: the cache's item)
    u64 source;            // the game image's identity (<game>_source(): sm_cache_fingerprint_file), 0 unknown
    const u8 *bytes;       // the track's file as the adapter holds it (valid while the track plays)
    size_t size;
    f32 level;             // the level the adapter plays it at (au_music_play's vol)
    // A fresh decoder over `b` (a copy of bytes, kept alive by the caller until close): pure, any thread.
    // Fills *s (stereo s16 at s->rate; it may loop); returns a handle for close, NULL if it doesn't decode.
    void *(*open)(const u8 *b, size_t n, AuStream *s);
    void (*close)(void *h);
} AuMusicSource;

// A game's sound decoded as its data has it, for an export (tools: sysaudio, which writes the games' narrator and
// system sounds into the import cache): its group (a bank, an archive group), its name in the game, its PCM (valid
// during the call).
typedef void (*AuExportFn)(void *user, const char *group, const char *name, const AuPcm *pcm);

// What the presentation framed this frame, for a stage's positional sounds: the view's centre and half-extents in the stage
// game's own units, and the tangent of the vertical half field of view (the frontend frames with 15 degrees). valid = false:
// nothing framed (sounds sit in the centre).
typedef struct AuView {
    f32 cx, cy, hx, hy, tan_half_fovy;
    bool valid;
} AuView;

typedef struct AuGame {
    void *self;
    bool (*want)(void *self, const SimEvent *ev);    // an event of this game's the adapter plays
    void (*spawn)(void *self, FxInst *fi);           // may set fi->user
    void (*cancel)(void *self, FxInst *fi);
    void (*final)(void *self, FxInst *fi);
    void (*destroy)(void *self);
    bool (*music)(void *self, AuMusicSource *out);   // the stage music playing now; false: none (NULL: never)
    // Play a song of the game on the mixer's music now, in place of what plays (the victory screen's jingle and results theme:
    // frontend/resmusic.h). `song` is the id the game's loaders take (the picks' track ids: Melee's hps name, Brawl's BRSTM stem,
    // Smash 4's bank, Ultimate's data name). A stream with loop points plays on, one without ends (the mixer's music_on drops).
    // False if it can't be found or decoded. NULL: the adapter has none.
    bool (*play_song)(void *self, const char *song);
    // The fx instance (the FxInst.user its spawn set) that started one of this adapter's voices (its AuVoiceDesc.tag): the rhythm studio's
    // per-sound clips. 0: unknown. NULL: the adapter can't tell.
    u32 (*voice_cause)(void *self, u32 tag);
    // Optional (NULL: none): once per frame in a match, the World's tick and the view. For a stage's own sounds, which are a
    // schedule of the match tick rather than sim events: the adapter plays what the tick reaches (a rollback replays nothing,
    // a tick that goes back resynchronises its loops). Tick -1 (view NULL): no match is running (its results): stop them.
    void (*stage)(void *self, s32 tick, const AuView *view);
} AuGame;

// What a game's adapter is built for (the frontend fills one per game in the match; Melee keeps its
// own MeleeAudioSetup). Everything is the game's own numbering; the adapter reads its data from the
// game's loaders (the game must be open), through the import cache where it decodes anything.
#define AU_SETUP_FIGHTERS 8
#define AU_SETUP_SONGS 10
typedef struct AuSetup {
    bool music;                          // the stage is this game's: its adapter plays the stage music
    s32 stage;                           // the stage's SessionStage.gkind in its game (-1 none / another game's)
    const char *stage_name;              // the game's stage name (match_<game>_stage), NULL none
    s32 nfighters;
    s32 fighter_kinds[AU_SETUP_FIGHTERS];   // this game's fighters in the match (MatchSlot.kind), and the
                                            // other bodies their players bring (forms, partners)
    s32 fighter_costumes[AU_SETUP_FIGHTERS];// each one's costume (MatchSlot.costume): Smash 4's and Ultimate's
                                            // voice and effect banks can be the costume's own
    // Whose sounds an entity's are: the fighter kind and costume of the entity, or of the fighter that
    // owns it (an article). False if it isn't known (the adapter then takes the first bank that has the
    // sound). Presentation only: read between steps, never by the sim. NULL: not known for any.
    bool (*who)(void *user, s32 entity, s32 *kind, s32 *costume);
    void *who_user;
    // With music: a track of the game chosen instead of the stage's own (the stage-track popup's, from
    // data/picks.toml; the inventory's track id: Brawl's BRSTM stem, Smash 4's snd_bgm_<id> bank, Ultimate's
    // ui_bgm id without "ui_bgm_"), NULL = the stage's own.
    const char *song;
    // Songs the match may play later, fetched with the build's files (ult_audio_prefetch): the results screen's jingles for its
    // fighters and the game's results theme (the same ids as play_song's). NULL entries end it. Ultimate's only: the other games'
    // songs are read from the image, no extraction.
    const char *songs_ahead[AU_SETUP_SONGS];
    // The adapter's reads after its build (a sound's bank on first use, a song asked for by play_song) come from what the build and
    // the prefetch fetched only: a file not there yet makes that sound or song silent instead of a seconds-long ultx run on the
    // main thread in the middle of a match or the victory screen. Ultimate's (the others read their images directly).
    bool play_local;
} AuSetup;
