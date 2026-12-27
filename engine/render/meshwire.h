// meshwire.h — a wireframe of what the model pass drew in one frame, as screen-space edges (the match-end transition,
// FRONTEND §3.10 "The victory screen"; app/victoryfx.c draws and explodes it). CPU only, no GPU code: render-side
// presentation (libm allowed), never sim state.
//
// The models that take part keep a compact copy of their vertices (position in bone space and palette slot) from their
// upload while retention is on (mesh_wire_retain, mesh.h: the app turns it on around the stages' uploads, so the
// wireframe is the world's geometry, the same for every game: whatever each game's stage draws through the mesh
// renderer). While a recording is open (meshwire_begin .. meshwire_end), every mesh_draw of such a model adds the
// edges of the triangles it drew, through the draw's own bone palette and view-projection, as normalized device
// coordinates: unique (an edge shared by two triangles once; a stage drawn in several passes once), back faces of
// culled draws and edges shorter than a few pixels skipped, those behind the camera dropped. Past the cap, the longest
// are kept.
#pragma once
#include "rmodel.h"
#include "sm_hit.h"   // Mat43

typedef struct MeshWireSrc MeshWireSrc;   // a model's retained vertices
typedef struct MeshWireEdge {
    f32 a[3], b[3];     // NDC x, y (y up) and depth z/w of the two ends (as the frozen camera saw them)
    f32 wa[3], wb[3];   // the same ends in world space (the palette applied, before the view-projection)
} MeshWireEdge;

MeshWireSrc *meshwire_src_make(const RmModel *m);
void meshwire_src_free(MeshWireSrc *s);
size_t meshwire_src_bytes(const MeshWireSrc *s);

// Open a recording for a fb_w x fb_h frame, keeping at most `cap` edges (0: the default, 30000). False when one is open
// already or memory runs out.
bool meshwire_begin(u32 fb_w, u32 fb_h, u32 cap);
bool meshwire_recording(void);
// A recording of the camera alone (cheap: no edges; meshwire_end returns none): the camera that drew the most retained
// vertices this frame, for meshwire_view_proj (a live camera followed frame by frame).
bool meshwire_begin_camera(u32 fb_w, u32 fb_h);
// The palette a later draw with bones NULL reuses (mesh_draw's rule): mesh_draw passes every palette it is given.
void meshwire_palette(const Mat43 *bones, u32 nbones);
// One draw call's parts (mesh_draw's arguments; `mirror` turns the front faces over, as MeshView.mirror). Each edge is
// tagged with its draw's view-projection (up to four cameras); the end keeps the camera with the most edges as the
// recording's (meshwire_view_proj) and leaves the others' out (a backdrop layer with a camera of its own), so every
// edge's world ends redraw through that one matrix where they were.
void meshwire_add(const MeshWireSrc *s, const RmDraw *d, u32 nd, const RmPart *p, u32 np, const u32 *parts, u32 nparts,
                  const f32 *view_proj, bool mirror);
// A part's bounds in world space under palette pal (the stage split's geometry class; false: no vertices).
bool meshwire_part_bounds(const MeshWireSrc *s, const RmDraw *d, u32 nd, const RmPart *p, u32 np, u32 part, const Mat43 *pal, u32 npal, f32 mn[3], f32 mx[3]);
// Close it: the edges (owned by the module until the next begin) and their count. Stats: the triangles seen, the unique
// edges found before the cap.
u32 meshwire_end(const MeshWireEdge **out, u32 *triangles, u32 *unique);
// The last recording's camera (world -> clip, column-major), false when it recorded no draw; and the edges it left out
// for another camera (a fifth camera's draws count one each).
bool meshwire_view_proj(f32 out[16]);
u32 meshwire_skipped(void);
