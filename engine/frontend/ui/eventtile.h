// eventtile.h — the stage select's Random tile while it is a special event (sevent.h): the tile it would be, glitching into the event's
// silhouette and back. Pure functions of the synced state (PartyState.event, FsState.tick), as the rest of the draw list.
#pragma once
#include "fsession.h"

typedef struct EventGlitch {
    bool on;          // the silhouette shows now
    char label[12];   // the tile's label now ("RANDOM" for an ordinary Random tile)
} EventGlitch;
EventGlitch eventtile_glitch(const FsState *st);
// Draws over the Random tile's art `r` (its label strip excluded) what the event adds; nothing when the tile is the ordinary one.
EventGlitch eventtile_draw(const FsState *st, UiDrawList *dl, UiRect r);
