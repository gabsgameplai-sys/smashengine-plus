// rostergraph.h — the Roster graph (FRONTEND §3.13 "The order"): the roster order's franchises as points in Dear ImGui, x their
// video-game popularity (left: more, as the select screen's left to right), y their Nintendo relevance (the line at 50: the Nintendo
// block above it), dragged to move. One copy for both editors of the order: the pose studio's layout lab (posestudio.cpp) and the
// the former cssmock mockup's panel (bg_ui.cpp). Only drawing and the drag: each caller keeps its own order and sorts it when a point moves.
// C++ (ImGui); built where Dear ImGui is (SM_IMGUI in the app, CSSMOCK_IMGUI in the mockup).
#pragma once

typedef struct RosterGraph {
    int n;                      // franchises
    const char *const *name;    // per franchise
    float *x, *y;               // per franchise, 0..100 (edited by a drag)
    const int *nf;              // per franchise, its fighters (shown after the name); NULL none
    int sel;                    // the selected franchise (a click selects), -1
    int drag;                   // the franchise being dragged, -1 (the widget's own; start it at -1)
} RosterGraph;

enum { ROSTER_GRAPH_MOVED = 1, ROSTER_GRAPH_BEGAN = 2, ROSTER_GRAPH_ENDED = 4 };

// Draws the graph over w x h of the current window (the rest of the window's room when 0) and follows the mouse: a press near a
// point selects it and starts a drag (BEGAN), a drag moves it (MOVED: x and y changed, kept to 0..100 at a step of 0.1, the
// order file's precision), the release ENDED. Returns those bits.
int roster_graph_draw(RosterGraph *g, float w, float h);

// After a list item (Selectable) at i of n: while it is held and the mouse has left it, the neighbour it should trade places with
// (ImGui's own reorder demo), else -1. The caller swaps.
int roster_list_drag_target(int i, int n);
