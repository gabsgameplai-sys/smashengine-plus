// daycam.h — the day victory scene's camera (research/ui/dayvic.md, FRONTEND.md "The day victory screen"): framed on the winner and 2nd place, then on
// the launch, then on the winner. Presentation only: a function of the scene's World and the plan (FsState.dh), with a smoothing state of its own that a
// rollback does not restore (the camera is local: another peer's view may differ).
#pragma once
#include "fsession.h"
#include "camera.h"

// The camera for the frame (the stage's units, as CameraPersp is for a match). False: no scene, or its fighters aren't in the World.
bool daycam_camera(const FSession *s, f32 alpha, f32 aspect, CameraPersp *cp);
