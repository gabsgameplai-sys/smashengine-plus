// matchcam.h — the match's game camera for the frontend (FRONTEND §3.5): Melee's in-match camera
// (engine/render/melee_camera.h), Brawl's (engine/render/brawl_camera.h, fed by games/brawl/brawl_cam.h) and Ultimate's (Brawl's
// controller with Ultimate's stage parameters, fed by ultcam.h) and Smash 4's (Brawl's controller with Smash 4's stage parameters, fed by
// sm4cam.h) fed from the World the frontend shows. The stage's game picks the camera, whatever the fighters' games. SSB64 keeps its own
// framing (ssb64cam.h) through the debug camera (engine/render/camera.h).
//
// Presentation, never sim: it reads the World and keeps its own state outside the Session, so it
// is never snapshotted, hashed or rolled back, and nothing in the sim reads it.
//
// Rollback. The game's camera smooths toward its target every tick, so it has state of its own.
// That state advances once per *displayed* tick (matchcam_tick after the session advanced, from
// the World it then shows), never inside a resimulation: a rollback that corrects the last few
// ticks changes what the camera sees next, and the smoothing absorbs it (the eye moves 27% of the
// way on Final Destination, the interest 5-10%), instead of the camera replaying the corrected
// ticks and jumping. Local play and netplay step it the same way; F2's rewind steps it forward
// over the rewound Worlds, which is harmless. Between displayed ticks the view interpolates the
// last two camera states (matchcam_view), as the fighters interpolate their poses.
#pragma once
#include "brawl_cam.h"
#include "brawl_camera.h"
#include "melee_camera.h"
#include "sm4cam.h"
#include "sm_sim.h"
#include "ultcam.h"

// Another game's fighter's KO subject on a Brawl, Smash 4 or Ultimate stage (matchcam.c foreign_subjects), per slot (port + 8 x partner).
typedef struct MatchCamKo {
    bool seen;
    Vec2 ko;          // where it was lost, easing to its revival point (stage units)
    s32 rebirth;      // its revival's ticks so far
} MatchCamKo;

typedef struct MatchCam {
    bool active;                       // the last tick's World is a Melee match with camera data
    MeleeCamStage stage;
    MeleeCam cam;
    MeleeCamXform prev;                // the camera one displayed tick earlier
    u32 tick;                          // World.tick of the last step
    s32 state[MCAM_MAX_SUBJECTS];      // each subject's motion state last step (-1: not present)
    // Brawl's: the camera, its subjects' memory, and the pose one displayed tick earlier and now
    bool brawl;
    BrawlCam bcam;
    BrawlCamFeed bfeed;
    BrawlCamPose bprev, bnow;
    // Ultimate's (the same controller and poses): its subjects' memory, the stage's parameters, the stage's match id
    // (matchcam_ult_stage; kept across a reset)
    bool ult;
    UltCamFeed ufeed;
    UltCamStageParams uparams;
    char ult_stage[48], ult_params_of[48];
    // Smash 4's (the same controller and poses): its subjects' memory, the stage's parameters, the stage's folder (matchcam_sm4sh_stage;
    // kept across a reset)
    bool sm4;
    Sm4CamFeed sfeed;
    Sm4CamStageParams sparams;
    char sm4_stage[48], sm4_params_of[48];
    MatchCamKo xko[16];                // the other games' fighters' KO subjects (Brawl's, Smash 4's and Ultimate's cameras)
    u64 enemy_in;                      // the Subspace enemies framed last step (bit: entity index), Brawl's, Smash 4's and Ultimate's cameras (matchcam.c enemy_subjects)
} MatchCam;

// Forget the camera (a new match, or a non-Melee one): the next tick snaps.
void matchcam_reset(MatchCam *c);
// One displayed tick: step the camera from the World the frontend now shows. A World whose tick
// hasn't moved on is ignored; one from another match (tick went back by more than a rewind, or the
// stage changed) resets first. False (and nothing to draw with) if the World isn't a Melee match
// with camera data.
bool matchcam_tick(MatchCam *c, const World *w);
// The Ultimate stage the session plays (its match id, assetcache.h match_ult_stage; NULL or "" none): its .stprm gives the
// camera's parameters (ultcam.h). Called before matchcam_tick; without it an Ultimate stage gets Final Destination's.
void matchcam_ult_stage(MatchCam *c, const char *stage_id);
// The Smash 4 stage the session plays (its MatchKey folder, assetcache.h match_sm4sh_stage: "End_f", "end/Gw3"; NULL or "" none): its
// _stprm.bin gives the camera's parameters (sm4cam.h). Called before matchcam_tick; without it a Smash 4 stage gets Final Destination's.
void matchcam_sm4sh_stage(MatchCam *c, const char *folder);
// The view between the previous displayed tick and the last one (alpha 0..1): eye, interest, fov.
void matchcam_view(const MatchCam *c, f32 alpha, Vec3 *eye, Vec3 *interest, f32 *fov_deg);

// The camera's inputs from a World (a subject per fighter body: port + 8 x × its body index, so Nana and
// the sleeping half of Zelda/Sheik have their own, as in the game): the stage's params and each
// fighter's box mode. `prev_state` is each subject's motion state at the last step (-1: none), to see
// a revival (Fighter_Spawn) or a form taking over start; `first` marks the match's first tick.
bool matchcam_stage(const World *w, MeleeCamStage *out);
s32 matchcam_fighters(const World *w, const s32 *prev_state, bool first, MeleeCamFighter *out, s32 max);
