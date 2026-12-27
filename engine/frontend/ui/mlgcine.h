// mlgcine.h — the MLG theme's final blow (theme.toml `ko_cinematic = "mlg"`; research/ui/mlg_theme.md): the timeline every part of the
// cinematic reads. A pure function of the session's close-up tick (FsState.closeup with closeup_kind VTC_MLG, ui/vtrans.h), which every
// peer steps alike, so the sim's pacing (synced) and every machine's pictures and sound (presentation) agree and a rollback is a seek.
//
// The clock is the cinematic's song: it starts at MLG_SONG_AT seconds on the hit's step and plays through at its own speed, so song time
// = MLG_SONG_AT + ticks / 60. The cuts sit on the song's own accents, measured from its level (50 ms windows), near the times the design
// names (22, 39, 45, 50 s):
//   18.00  MLG_FREEZE   the hit: the victim still in its hit stop, time slowed almost to nothing; the colour drains, red and green rims
//   22.50  MLG_STILLS   the first drop: MLG_NSTILLS slow-motion moments of the match, a hard cut each (on the song's accents: mlgcine_still_start)
//   34.07  MLG_FALL     beat 1: the last one, staged: the victims falling, three camera angles cut on beats 1, 2, 3 (still slow motion, still graded)
//   36.17  MLG_RUN      beat 4: full speed: the winner running at the viewer, three camera angles cut on beats 4, 5, 6
//   38.28  MLG_RUNUP    beat 7: a camera on the ledge: the winner runs in and takes one jump (leaving the ground on beat 8), slowing so it is still rising at the cut
//   39.70  MLG_SPIN     beat 9: the winner's double jump, seen from straight behind, the world turning about it (the zoom to the eyes keeps its old timing)
//   42.00  MLG_POV      the winner's own view down a scope, turning, the victims centred in the crosshair on each of beats 10 .. 18
//   44.95  MLG_NOSCOPE  beat 18, the second drop: the shot (its sound, the hit marker, the flash), the scope dropping, the blast's start
//   45.65  MLG_REPLAY   two beats on: three moments of the winner's from the match log, cut on the beats (else the final blow played again from just before
//                       the kill move to the freeze's moment: app/mlgdirector.c "MLG_REPLAY"), under a pile of overlays (shake, the theme's pictures, hit
//                       markers, rainbow words: app/mlg_hype.h); the crowd cheers
//   50.00  MLG_RETURN   the song dies down: the freeze again, held (the pause: the crowd and the overlays hold too)
//   51.28  MLG_RESUME   the song comes back: the colour returns and the match goes on at full speed (the launch, the KO); the crowd goes on
//
// The beats (MLG_BEAT*) are the player's own, marked in the rhythm studio on 2026-12-21 (the chart "GET BLAZED (cinematic)",
// <cache>/themes/rhythm/mlg_media_music_get_blazed_ogg.toml): two clusters, nine before the scope and nine in it. They are constants here, never
// read from the chart at run time.
#pragma once
#include "sm_types.h"

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum MlgShot {
    MLG_NONE, MLG_FREEZE, MLG_STILLS, MLG_FALL, MLG_RUN, MLG_RUNUP, MLG_SPIN, MLG_POV, MLG_NOSCOPE, MLG_REPLAY, MLG_RETURN, MLG_RESUME, MLG_SHOTS
} MlgShot;

#define MLG_SONG_AT 18.0F   // the song's second on the hit's step
// Ticks from the shot (MLG_NOSCOPE) to the explosion's start: the picture (app/mlg_trick.c) and the blast's sound (app/audio.c mlg_music) both read this.
#define MLG_BLAST_TICKS 3u
#define MLG_NSTILLS 6       // the match's own moments (the seventh, staged one is MLG_FALL)

// The player's beats on get_blazed.ogg (song seconds, 1-based: mlgcine_beat(1) .. mlgcine_beat(MLG_NBEATS)). 1-3 FALL's three cuts, 4-6 RUN's three
// angles, 7 RUNUP's cut, 8 the winner leaving the ground, 9 SPIN's cut; 10-18 the victims centred in the scope's crosshair, 18 the shot (MLG_NOSCOPE).
#define MLG_NBEATS 18
f32 mlgcine_beat(s32 i);
// The beat's spacing after the drop (the scope's nine beats' mean, carried on: the replay's overlays pulse on it), seconds.
#define MLG_BEAT_PERIOD ((44.9422F - 42.1351F) / 8.0F)
// MLG_REPLAY (the final blow's replay, when there is no moment of the winner's to show): the song second the replayed kill move lands (the hit's own tick reached), on the beat grid ten beats after the shot (48.45 s, a strong onset). The
// footage before it plays in slow motion, eased; the hit's stop after it creeps on to the pause (app/mlgdirector.c replay_pos).
#define MLG_REPLAY_HIT (44.9422F + 10.0F * MLG_BEAT_PERIOD)

// The close-up tick still i starts on (i 0 .. MLG_NSTILLS; MLG_NSTILLS is MLG_FALL's start): on the song's strong onsets, near the even division.
u32 mlgcine_still_start(s32 i);
// The close-up tick at which still i's contact lands (MLG_STILL_CONTACT_U of the way through it): the slow motion (app/mlg_stills.c) puts the impact there and
// app/audio.c plays the hit's sound on it.
#define MLG_STILL_CONTACT_U 0.40F

// The close-up tick a shot starts on (FsState.closeup's numbering as drawn: 0 the hit's step). MLG_RESUME's is the first tick of full pace.
u32 mlgcine_start(MlgShot shot);

typedef struct MlgCine {
    MlgShot shot;
    s32 still;    // MLG_STILLS: which (0 .. MLG_NSTILLS - 1), else 0
    f32 u;        // 0..1 through the shot (MLG_STILLS: through this still); MLG_RESUME: 0
    f32 sec;      // seconds into it
    f32 song;     // the song's second
} MlgCine;

// The timeline at close-up tick c (+ alpha to the next). MLG_RESUME from mlgcine_start(MLG_RESUME) on.
MlgCine mlgcine_at(u32 c, f32 alpha);

// Whether the sim steps at close-up tick c (c >= 1), the victim's hit stop at the hit being `stop` ticks: a few of the stop's records spread
// over the freeze (never its last two, so nobody leaves the stop), none from the first cut to the resume, then every tick.
bool mlgcine_steps(u32 c, u32 stop);

// --- the rewind: a final blow nobody predicted (2026-12-14, PB-MLG-REWIND; its opening 2026-12-24, MLG-KOCAM) ---------------------------------
// A KO that decides the match, on a victim whose last damaging hit by an opponent came at most MLG_REWIND_TICKS World ticks earlier, starts the
// cinematic ON THE KO'S STEP (FsState.closeup_rw != 0). The session's sim is not rolled back and not stepped: it holds at the KO. The close-up runs
// the cinematic as above from its tick 0 (the song starts with the freeze on the KO's step, as a predicted one's does on the hit's), the launch played
// again after the resume until it reaches the KO's World tick, and then the decision the KO's step held. The freeze is of the KO's own World, slowed:
// a presentation copy of it stepped MLG_KO_SLOW's records over the freeze (app/mlgdirector.c). From the first cut on the pictures are the match at the
// hit's tick (nightrec_sim_at), stepped as the predicted cinematic's sim would have been (mlgcine_steps spends the hit's stop in the freeze: the copy's
// records), so the pause (RETURN) and the resume show the hit and the launch to the KO.
#define MLG_REWIND_TICKS 180u   // the hit may be this many World ticks before the KO
// The pace of a rewind's freeze (the KO's copy): mlgcine_steps(c, MLG_KO_SLOW), the freeze's slowest motion (a twelfth of real time; there is no hit
// stop to spend at the KO).
#define MLG_KO_SLOW 255u

// The records the hit's stop spends in the freeze (the count of mlgcine_steps over the freeze).
u32 mlgcine_freeze_records(u32 stop);
// A rewind whose hit was d World ticks before the KO, the hit's stop `stop`: the close-up counter's last held tick (FsState.closeup_rw). The sim does not step through
// c <= it; the launch's replay reaches the KO on the last one (the close-up counter's drawn tick is the cinematic's: closeup - 1).
u32 mlgcine_rw_hold(u32 d, u32 stop);
// How many World ticks after the hit the pictures' copy has reached at the cinematic's tick ct (0 = the hit's own), the hit being d ticks before the KO: the stop's
// records spread over the freeze, none to the resume, then every tick, never past the KO.
u32 mlgcine_replayed(u32 ct, u32 stop, u32 d);

#ifdef __cplusplus
}
#endif
