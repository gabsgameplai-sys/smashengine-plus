// artfaces.h — where the face is in the official artwork (the Launch Day poster select; data/themes/launch_day/faces.toml), so the
// poster cells and player boxes can centre the art on it: the Ultimate renders (chara_3) are full-body at wildly different framings, and
// a plain "cover" crop of the middle cuts some heads off and leaves others small. Presentation only: nothing here reaches the session.
//
//   [global]        target = [x, y]   where the face sits in the cell (fractions of its width and height; default [0.5, 0.3])
//   [<id>]          one fighter: the manifest's canonical id ("kirby")
//   [<id>.c<N>]     costume N only (a remodel's render differs); its fields override the fighter's one by one
//
//   face    [x, y]  the face's centre in the render (fractions of its width and height, y down). A fighter without one is cropped as
//                   before (centred, covering the cell)
//   zoom    x       1 fits the render to cover the cell; 2 shows half of it, about the face (default 1)
//   offset  [x, y]  the art moved by these fractions of the cell (+x right, +y down) after the face is placed
//
// The window of the render the cell shows (artface_window) and its fit to the render's edges (artface_fit) are shared by the renderer
// (app/models.c image_hook) and the art studio (app/artstudio.cpp), so the preview is the draw.
#pragma once
#include <stdbool.h>
#include <stddef.h>

#include "manifest.h"
#include "sm_types.h"

#define ARTFACE_MAX 512
#define ARTFACE_ID_MAX 48
#define ARTMASK_MAX 96
enum { AF_FACE = 1, AF_ZOOM = 2, AF_OFFSET = 4 };   // the fields a table sets

typedef struct ArtFace {
    char id[ARTFACE_ID_MAX];
    s16 costume;                 // -1 the fighter's
    s32 kind;                    // its Ultimate kind (artfaces_bind), -1 none
    u32 set;                     // AF_*
    f32 face[2], zoom, off[2];
} ArtFace;

typedef struct ArtFaces {
    s32 n;
    f32 target[2];               // [global] target
    char layer[ARTMASK_MAX][ARTFACE_ID_MAX];   // [global] layers: the masked fighters bottom to top
    s32 nlayer;
    ArtFace t[ARTFACE_MAX];
} ArtFaces;

typedef struct ArtFaceParams {
    bool on;                     // a face is set (else the plain cover crop)
    f32 face[2], zoom, off[2], target[2];
} ArtFaceParams;

void artfaces_init(ArtFaces *a);
int artfaces_parse(ArtFaces *a, const char *text, char *err, size_t errlen);   // 0, or -1 with "line N: ..."
int artfaces_load(ArtFaces *a, const char *path, char *err, size_t errlen);    // a missing file is empty: 0
char *artfaces_text(const ArtFaces *a);                                        // the file, malloc'd
bool artfaces_save(const ArtFaces *a, const char *path, char *err, size_t errlen);
ArtFace *artfaces_table(ArtFaces *a, const char *id, s32 costume);             // the table, created if absent (NULL: full)
const ArtFace *artfaces_find(const ArtFaces *a, const char *id, s32 costume);
void artfaces_prune(ArtFaces *a);                                              // tables that set nothing dropped
// The Ultimate kinds of the tables' fighters (the renderer finds a table by the image's kind).
void artfaces_bind(ArtFaces *a, const Manifest *mf);
// A fighter's costume resolved (costume tables over the fighter's): by id, or by Ultimate kind.
void artfaces_resolve(const ArtFaces *a, const char *id, s32 costume, ArtFaceParams *out);
bool artfaces_for_kind(const ArtFaces *a, s32 kind, s32 costume, ArtFaceParams *out);

// The painted masks (the part of a render that may leave its cell: a raised fist, a head over the top) and the layers they stack in. A
// mask is a small coverage grid over the whole render (ARTMASK_W wide, the render's aspect tall), kept beside the faces file as
// masks/<id>.pgm (an 8-bit P5): painted in the art studio. The poster select draws the masked part of a fighter's render again over
// the neighbours, unclipped (UI_IMGF_OVERFLOW), in layer order: later (higher) over earlier; a fighter the file's `layers` doesn't
// list sits above the listed ones in the poster's reading order (top left first, then to the right: later on top).
#define ARTMASK_W 160
typedef struct ArtMask {
    char id[ARTFACE_ID_MAX];
    s32 kind;                    // its Ultimate kind (artmasks_bind)
    u16 w, h;
    u8 *a;                       // w * h coverage (owned), 0 none
} ArtMask;

typedef struct ArtMasks {
    s32 n;
    ArtMask m[ARTMASK_MAX];
    u32 gen;                     // bumped by every edit (the renderer's masked images are rebuilt)
} ArtMasks;

ArtMask *artmask_find(ArtMasks *k, const char *id);
ArtMask *artmask_get(ArtMasks *k, const char *id, f32 image_aspect);   // created (cleared) if absent: NULL when full
bool artmask_empty(const ArtMask *m);
void artmasks_bind(ArtMasks *k, const Manifest *mf);
const ArtMask *artmask_for_kind(const ArtMasks *k, s32 kind);                // a non-empty mask, else NULL
void artmasks_load(ArtMasks *k, const char *faces_path, const Manifest *mf);   // <dir of faces_path>/masks/<id>.pgm for every Ultimate fighter
void artmasks_save(const ArtMasks *k, const char *faces_path);                 // written; an empty mask's file removed
// The layer of a fighter (its id) among those with masks: its place in `layers` (0 the bottom), else above them by `reading` (the poster
// slot): the larger is on top.
s32 artfaces_layer(const ArtFaces *a, const char *id, s32 reading);

// The render's window shown in a cell (uv, may reach past 0..1) for the params, the render's aspect (w / h) and the cell's.
void artface_window(const ArtFaceParams *p, f32 image_aspect, f32 cell_aspect, f32 uv[4]);
// The window cut to the render: clip (x0, y0, x1, y1: the cell's rect) shrinks to where the render is, uv to 0..1.
void artface_fit(f32 uv[4], f32 clip[4]);
