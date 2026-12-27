// rhstudio.h — the rhythm studio (`--rhythm-studio`; FRONTEND.md "The rhythm studio"; research/ui/rhythm_mode.md §7): the rhythm mode's
// authoring tool, a Dear ImGui window over the whole app (no session), in the other studios' manner. Pick a song from the ones the themes
// use (the content folder's songs.toml library and every theme's audio files); its chart is <content folder>/rhythm/<song>.toml.
// Two screens (the third, Scenes, edited the pre-baked scene mode's combo scenes; it went with that mode on 2026-12-23):
//   Beats   the song's taps (they follow its notes, not a tempo). The waveform fills the screen, the song's note attacks (its onset
//           envelope) under it, every tap a line coloured by how far it sits from the note's attack, a tap stack beside it (a row a tap, the
//           song's attacks ±150 ms around it) and an overview of the song. T (or J) taps while it plays, at the key's own timestamp on the
//           song's heard clock, less the output latency; paused, a left click adds a tap where the dashed ghost line shows. A tap snaps
//           onto the strongest attack within 50 ms. The playback's taps replace the taps they cover when it pauses. Drag, delete, nudge
//           and snap taps; one click sound on every tap; undo / redo; ctrl+S saves (only the chart's [beats] is rewritten).
//   Takes   the chart's NOTES, recorded by playing along on a pad: Record plays the song at a chosen speed (0.5-1.0, default 0.8) and
//           keeps the pad's hits on the ten lanes (rhythm_take.h's detector) as a TAKE in song time, saved as <chart>.takes/<n>.toml. The
//           takes are rows over the waveform and the beat map; notes are picked from them into the chart (click, box-select, Enter), deleted
//           and nudged; Combine proposes the notes N of the chosen takes agree on (+-W ms, optionally snapped to the beat grid), shown as a
//           row of their own to accept or edit. Save writes the chart as format 2. "Stick feel" edits <content>/rhythm/stick.toml.
//           SECTION NOTES: free text on spans of the song on a NOTES row (drag there, or N), saved to <chart>.takes/notes.toml
//           (rhythm_sections.h), never into the chart.
//           A take keeps how long each press-lane hit was held (rhythm_take.h RhTakeNote.hold_ms), drawn as a lighter bar after the hit.
//           "Shift takes..." moves takes recorded at another latency to the latency field's (or by N ms), one undo step.
// The waveform's VIEW (Beats and Takes; rhythm_wave.h): classic, BANDS (low / mid / high lanes) or a SPECTROGRAM, each band's attacks over
// them. Paused, dragging the playhead or the ruler SCRUBS: the playhead snaps to a step that follows the zoom and a short grain of the song
// plays at each step; , and . step it. Saved in studio.toml.
// The latency field (Beats and Takes): --audio-offset-ms, else <content>/rhythm/studio.toml's latency_ms. "Calibrate..." measures it: a
// metronome played as the song, the player's pad taps (or Space) on its clicks timed as a take's hits are, their median offset (rhythm_take.h
// "latency calibration"); "Use N ms" sets and saves it.
// The Takes screen's FIGHT preview (research/ui/rhythm_fight.md §10): two Melee CPUs land a contact on every note (close notes merged), on
// the app's local match stepped to the song's clock. Its HIT SOUND (§13, the combo; blob by default) plays only each contact's hit sound, one
// short burst with its attack on the note, every other game sound muted; or the SOUND GATE (the game sounds that start around a target, 150 ms
// before to 300 ms after, at full level, the rest at -24 dB or muted), all, or a synthetic burst. "snap hits" (to notes) plans each contact
// early by its hit sound's lead and delays the sound by the rest of a frame, its peak on the note (blob: only the heavy hits, which are
// otherwise trimmed). The settings are in studio.toml.
// Presentation tooling: nothing here reaches a session, the sim or netplay.
#pragma once
#include <SDL3/SDL.h>

#ifdef __cplusplus
extern "C" {
#endif

#include "audio.h"
#include "rhythm_chart.h"
#include "rhythm_take.h"
#include "rhythmfight.h"
#include "theme.h"

// A connected gamepad as the record mode reads it: its slot (input.h), its state polled at `ns`, its name and a short tag for the bar
// ("port 2" for a GameCube adapter port, "pad 1" for an SDL pad, "router 1").
typedef struct RhStudioPad {
    s32 slot;
    PadFrame pad;
    u64 ns;
    char name[48], tag[16];
} RhStudioPad;

typedef struct RhStudioMatch {
    void *user;
    void (*stop)(void *user);
    void (*set_rect)(void *user, s32 x, s32 y, s32 w, s32 h);   // its area in the frame (GL px, y up)
    // The Takes screen's fight preview (research/ui/rhythm_fight.md §10): a local session, a Melee match of fighters f1 and f2 (manifest
    // ids) on Final Destination, both ports the rhythm fight's conductor in list mode, the game's sounds on; stop() ends it. fight_state: -1
    // none, 0 loading (the match, its countdown, the conductor's measures), 1 ready (held until armed and clocked).
    bool (*fight_start)(void *user, const char *f1, const char *f2, char *err, size_t errlen);
    s32 (*fight_state)(void *user);
    // The preview's song begins at song ms from_ms (the next step is that ms's): the notes' song ticks (60 a second of the song, unmerged)
    // become the conductor's targets, merged with `gap` ticks (RF_MERGE_GAP); click: a click on every target.
    void (*fight_arm)(void *user, const s32 *song_ticks, u32 n, s32 gap, f64 from_ms, bool click);
    // Once a frame: mode 0 holds the match; 1 steps it to the song's render position (app_audio_rhythm_render: a sound it starts is heard with
    // the song at that time); 2 steps it to song ms `ms` unpaced (an offline run).
    void (*fight_clock)(void *user, s32 mode, f64 ms);
    bool (*fight_stats)(void *user, RfStats *out);
    // Melee's runnable fighters (manifest ids and labels), up to max.
    s32 (*fight_roster)(void *user, char (*ids)[24], char (*labels)[24], s32 max);
    // The fight's sound settings (set every frame, any time). The SOUND GATE (research/ui/rhythm_fight.md §11): with `gate`, a game sound whose
    // event's song time is within [target - pre_ms, target + post_ms] of one of the conductor's targets (the armed notes, merged) plays at full
    // level and any other at outside_db (<= RHS_GATE_MUTE_DB: muted), decided as it starts and kept for its whole life. The clicks are never
    // gated. SNAP (§12): each contact planned whole ticks before its target by its hit sound's lead, the sound delayed by the rest, so its
    // peak lands on the note (from the next plan on). `mode` (RF_SND_*, §13): the BLOB (the default: each contact's hit sound alone, one compact
    // burst with its attack on the note, every other game sound muted), the gate, all, or a synthetic burst; gate and snap apply to gate and all.
    void (*fight_sound)(void *user, s32 mode, bool gate, f32 pre_ms, f32 post_ms, f32 outside_db, bool snap);
} RhStudioMatch;

#define RHS_GATE_PRE_MS 150.0F    // the sound gate's defaults: before a target, after it, and the level outside (dB)
#define RHS_GATE_POST_MS 300.0F
#define RHS_GATE_OUT_DB (-24.0F)
#define RHS_GATE_MUTE_DB (-60.0F) // the outside slider's bottom: muted

typedef struct RhStudioEnv {
    AppAudio *audio;           // the app's (the song, the click; its clock)
    const ThemeLib *themes;
    const SongLib *songs;      // the content folder's library (NULL: none)
    const char *user_dir;      // the content folder: the charts are its rhythm/ folder
    f32 audio_offset_ms;       // --audio-offset-ms: the output's latency, taken off a tap
    RhStudioMatch match;
    // The record mode's pads: EVERY connected gamepad (SDL pads, each GameCube adapter port, the pad router's ports; never the keyboard,
    // whose keys are the studio's), each its state at the frame's top and the time it was read (SDL_GetTicksNS). Returns the count. NULL:
    // none ever.
    s32 (*pads)(void *user, RhStudioPad *out, s32 max);
    // A pad's time-stamped changes (input.h "Time-stamped samples"): the samples since the last call (ns on SDL's clock), oldest first, up
    // to `cap`, and *timing its source's input_timing_key / *label its bar label; -1 when the source gives no times (the studio then reads
    // its poll once a frame, as before). NULL: never.
    s32 (*pad_samples)(void *user, s32 slot, RhPadSample *out, s32 cap, const char **timing, const char **label);
    const char *record_song;   // --rh-record SONG (a key or a title fragment): open on it, on the Takes screen, recording armed
    f32 record_speed;          // --rh-speed (0: 0.8)
    bool audio_offset_given;   // --audio-offset-ms was given: it wins for the session; else the latency is rhythm/studio.toml's latency_ms
} RhStudioEnv;

void rhstudio_open(const RhStudioEnv *env);
void rhstudio_close(void);
bool rhstudio_is_open(void);
// The window closed or the app asked to quit: true (the quit held) while the studio has unsaved taps, notes or section notes;
// it asks Save / Don't save / Cancel and sends the quit again on Save or Don't save.
bool rhstudio_hold_quit(void);
// Inside the app's ImGui frame (imgui_ui_frame's studio branch).
void rhstudio_frame(void);
// The app's events, first: the studio's keys (a tap is timed by its event). True: taken.
bool rhstudio_event(const SDL_Event *ev);
bool rhstudio_busy(void);   // a screenshot run waits: the fight preview's match is loading

#ifdef __cplusplus
}
#endif
