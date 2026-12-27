// notes.h — every local match recorded, and push-to-talk voice notes pinned to its ticks (docs/PLAYTEST.md "Voice notes").
//
// Developer builds only (SM_PLAYTEST_NOTES, CMakeLists.txt: on unless CMAKE_BUILD_TYPE is Release, the distributed
// builds' type); without it every call below is an empty inline and nothing of this is compiled.
//
// Every local match, however it was started (the menus, a quick match, any game and player count), is recorded from its
// first tick to its end (the results, or a pause-menu quit) into its own folder under <cache>/playtest_notes/:
//   <date>_<time>_<game>_<fighters>/
//     match.smrep          the frames each tick stepped with and every tick's checksum (replay.h, a local descriptor
//                          with kind=match: playtest.h's --replay plays it), from the match's first tick
//     match.smrep.markers  "<n> <tick>" per note (the --replay path's markers: note n is marker n)
//     match.smrep.places   "<tick> <port> <x> <y> <facing>" per place command (a debug edit of the sim, not an input: the
//                          replay applies it after the same tick, so a verify session's start-of-match place replays exactly)
//     snapshot.bin         the session's whole state after the match's first step (fsession_save): the replay starts there
//     match.desc           the MatchDesc the select screen produced (binary, this build's layout: the replay loads its assets)
//     setup.json           the same for reading: games, fighters, costumes, stage, rules, seed, content hash, build id
//     notes.jsonl          one line per note (the press and release ticks, the wall time, its clip, the transcript)
//     note_NNN.wav         each note's audio (16 kHz mono)
//
// No hitch: the sim thread only copies into memory. The per-tick frames go into a queue a writer thread drains into the
// files; a match's end is queued, never waited for. The microphone opens lazily on the first press (the system's
// permission prompt appears then, not at launch), on the writer thread, and captures from SDL's audio callback; a release
// hands the clip to a transcription thread that writes the WAV and runs whisper.cpp's whisper-cli at low priority on two
// CPU threads (no GPU), then fills the note's transcript in. A note is kept with an empty transcript if that fails.
//
// The push-to-talk key is settings.ini's note_key (an SDL scancode; default the backtick, SDL_SCANCODE_GRAVE, which no
// game binding uses). Test hooks (headless, never the real microphone): --note-wav FILE feeds that file in place of the
// mic, --note-at A:B[,A:B] holds the key over those match ticks (counted from the match's first tick), --pause-quit-at T
// quits from the pause menu at match tick T. $SM_NOTES=off turns recording and notes off at run time (the frame-time
// measurement stays, for comparison); --notes-dir DIR (or $SM_NOTES_DIR) puts the folders elsewhere.
#pragma once
#include <stdio.h>

#include "fsession.h"
#include "uidl.h"

typedef struct NotesConfig {
    const char *dir;          // the folders' root (NULL: <cache>/playtest_notes)
    const char *wav;          // --note-wav: the mic's stand-in (NULL: the real microphone)
} NotesConfig;

// What the app knows of the match beyond the session: the content table's hash and the match's assets hash.
typedef struct NotesMeta {
    u64 content_hash, assets_hash, seed;
    const SessionContent *content;
} NotesMeta;

#if SM_PLAYTEST_NOTES
void notes_init(const NotesConfig *c);
// At quit: the queued writes and transcriptions finish (bounded wait), the threads end.
void notes_shutdown(void);
bool notes_on(void);
// After a local step: does a match begin with it (its first step, or a restarted match)? Cheap; then notes_begin.
bool notes_starts(const FSession *s, u32 phase_before, u32 match_before);
void notes_begin(const FSession *s, const NotesMeta *m);
// Every local step (after notes_begin where it applied): the step's frames; a gap (a rewind) or the end of the match
// closes the recording (queued).
void notes_tick(const FSession *s, const PadFrame *in);
// A place command moved P(port+1) to (x, y) facing `facing` after the last recorded tick: kept in match.smrep.places.
void notes_place(const FSession *s, s32 port, f32 x, f32 y, s32 facing);
// The session is gone (stopped, the app quits): the recording closes (queued).
void notes_session_end(void);
// The push-to-talk key, down or up (its repeats ignored by the caller). `s` the local session (NULL: none).
void notes_key(bool down, const FSession *s);
// Once a frame: `frame_ns` the frame's duration (the frame-time log around a match's end and a note), the HUD's state.
void notes_frame(u64 frame_ns, u64 now_ns);
// The HUD: a recording badge while the key is held, then "NOTE n SAVED" and the transcript for a few seconds.
void notes_hud_draw(UiDrawList *dl, f32 x0, f32 y0, f32 x1, f32 y1, u64 now_ns);
// A match folder's replay: `rec` its match.smrep (or the folder); its MatchDesc and snapshot (malloc'd, fsession_state_size
// bytes). False with a reason when the files are missing or another build's.
bool notes_replay_load(const char *rec, MatchDesc *d, void **snap, char *err, size_t errlen);
// "FOLDER" -> "FOLDER/match.smrep" when FOLDER is a directory (into out), else the path itself.
const char *notes_replay_path(const char *arg, char *out, size_t n);
#else
static inline void notes_init(const NotesConfig *c) { (void)c; }
static inline void notes_shutdown(void) {}
static inline bool notes_on(void) { return false; }
static inline bool notes_starts(const FSession *s, u32 phase_before, u32 match_before) { (void)s, (void)phase_before, (void)match_before; return false; }
static inline void notes_begin(const FSession *s, const NotesMeta *m) { (void)s, (void)m; }
static inline void notes_tick(const FSession *s, const PadFrame *in) { (void)s, (void)in; }
static inline void notes_place(const FSession *s, s32 port, f32 x, f32 y, s32 facing) { (void)s, (void)port, (void)x, (void)y, (void)facing; }
static inline void notes_session_end(void) {}
static inline void notes_key(bool down, const FSession *s) { (void)down, (void)s; }
static inline void notes_frame(u64 frame_ns, u64 now_ns) { (void)frame_ns, (void)now_ns; }
static inline void notes_hud_draw(UiDrawList *dl, f32 x0, f32 y0, f32 x1, f32 y1, u64 now_ns) { (void)dl, (void)x0, (void)y0, (void)x1, (void)y1, (void)now_ns; }
static inline bool notes_replay_load(const char *rec, MatchDesc *d, void **snap, char *err, size_t errlen)
{
    (void)rec, (void)d, (void)snap;
    if (errlen) snprintf(err, errlen, "this build has no match recordings (SM_PLAYTEST_NOTES off)");
    return false;
}
static inline const char *notes_replay_path(const char *arg, char *out, size_t n) { (void)out, (void)n; return arg; }
#endif
