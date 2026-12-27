// fuzz_adapt.h — what the fuzzer (tools/fuzz/smfuzz.c, docs/FUZZ.md) reads of a fighter, per game.
//
// Read only: every function here looks at a World between two steps and changes nothing, so the sim
// computes the same bytes with or without the fuzzer watching. The game-agnostic parts come from the
// core (StateMachine, Posture, Link, GameModule.split's state classes); this adapter adds what each
// game keeps in its own extension block: the motion it plays, the frame, and the pose the renderer
// draws (engine/frontend/app/models.c poses every game's fighters from the sim's own bones).
//
// A new game plugs in by filling one FuzzAdapter (fuzz_adapt.c).
#pragma once
#include "sm_sim.h"

typedef struct FuzzPose {
    s32 motion;          // the game's motion / subaction / animation id the fighter plays (-1 none)
    f32 frame;           // its frame
    s32 njoints;         // joints compared (0: the game's pose isn't compared, see clip_missing)
    s32 posed;           // joints whose local transform differs from the skeleton's rest (bind) pose
    bool have_pose;      // njoints/posed are meaningful
    bool clip_missing;   // the motion names an animation the match's assets don't have (the renderer draws rest)
    bool hidden;         // the model isn't drawn now (a script hid it, an egg, a star KO)
    const BonePose *bones;   // the local pose compared (njoints of them; the adapter's buffer, valid until its next call), or NULL
    const Skeleton *skel;    // its skeleton (the parents)
    // The game's own previous status where it keeps one (Brawl), else -1: when it changes and the status is the same, the
    // status was left and begun again within the tick (Brawl's chain Appeal -> Wait -> Turn -> Appeal: a buffered turn and taunt)
    s32 prev_status;
    // A turn of the game's own in progress that turns the facing round at its middle step whatever the status (Brawl's
    // soTurnModule: a multi-jumper's jump with the stick back, then an aerial out of it, Meta Knight's and Pit's reversed air attacks)
    bool turning;
} FuzzPose;

typedef struct FuzzAdapter {
    GameId game;
    const char *name;            // "melee"
    const char *default_stage;   // a flat stage of the game (the match key's stage name)
    // The fighter's status as a name for reports (NULL: the number is printed).
    const char *(*status_name)(const World *w, const Entity *e);
    // The motion, frame and pose (see FuzzPose). Never changes the World.
    void (*pose)(const World *w, const Entity *e, FuzzPose *out);
    // Props drawn from the fighter's state (a copy hat, a held tool) that the draw code would look for and not find:
    // a short description into `out` and true, else false (NULL: the game has none checked). Never changes the World.
    bool (*prop_missing)(const World *w, const Entity *e, char *out, size_t n);
    // The joints' world matrices the renderer draws the fighter with (models.c takes the same), their count; NULL: the
    // game's renderer composes the local pose itself (Melee) or isn't compared (SSB64). Read only.
    u32 (*pose_world)(const World *w, const Entity *e, Mat43 *out);
} FuzzAdapter;

const FuzzAdapter *fuzz_adapter(GameId game);
