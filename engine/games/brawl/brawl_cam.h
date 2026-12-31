// brawl_cam.h — what Brawl's match camera (engine/render/brawl_camera.h) is fed from a World: the stage's camera block
// (match setup keeps it in MatchAssets.game_words[SM_GAME_BRAWL][BRAWL_WORD_CAMERA]) and each fighter's subject.
//
// Presentation, never sim: this reads the World and keeps its own memory (BrawlCamFeed) outside it. A fighter has two
// camera subjects in the game (soCameraModuleImpl's array of two): the normal one, on while it is up, and the KO one,
// which holds the place it was lost and, in Rebirth, glides to the revival point (claim brawl.camera.ko-subject).
#pragma once
#include "brawl_camera.h"
#include "brawl_game.h"
#include "brawl_stage.h"

// The first tick the camera controller runs (cmAIController +0x94 bit 4 set: Dolphin tick 208 in a 2-player VS match; the match's GO is
// tick 211). Before it the entrance cameras run, which are not reproduced: the camera sits on its target (claim brawl.camera.start).
#define BRAWL_CAM_START_TICK 208
#define BRAWL_CAM_BLOCK_WORDS 19
// The block's floats (big-endian in the arena): [0..3] camera limits L R T B, [4..7] blast zone L R T B, [8] min distance,
// [9] max distance, [10] yaw factor, [11] tilt factor, [12..14] centre, [15] tilt (radians), [16] fov (radians),
// [17] time scale, [18] bubble. The STPM floats are BrawlStageInfo.stpm_cam; without them the game's defaults (Stage::testStageInfoInit).
// The centre is the position model's CamCntrN point.
void brawl_cam_block_from_stage(const Stage *st, const BrawlStageInfo *info, f32 out[BRAWL_CAM_BLOCK_WORDS]);

// The match's camera stage from the World; false: not a Brawl-stage match / assets without the block.
bool brawl_cam_stage(const World *w, BrawlCamStage *out);

#define BRAWL_CAM_FIGHTERS 16
typedef struct BrawlCamSlot {
    bool seen;             // the fighter has been seen
    bool up;               // the normal subject was on last tick
    Vec2 ko;               // the KO subject's place (its last normal place until Rebirth)
    s32 rebirth_ticks;     // ticks it has been in Rebirth, before the platform's arrival
} BrawlCamSlot;
typedef struct BrawlCamFeed { BrawlCamSlot f[BRAWL_CAM_FIGHTERS]; } BrawlCamFeed;
void brawl_cam_feed_reset(BrawlCamFeed *f);
// The shown subjects this tick (the normal ones, and the KO ones of fighters that are down), after the sim's tick.
s32 brawl_cam_subjects(const World *w, BrawlCamFeed *feed, BrawlCamSubject *out, s32 max);
