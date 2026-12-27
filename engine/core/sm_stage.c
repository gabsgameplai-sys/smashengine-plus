// sm_stage.c — stage geometry helpers (sm_stage.h).
#include "sm_stage.h"

#include <stdlib.h>
#include <string.h>

Vec2 stage_line_vert(const Stage *st, s32 line, s32 i)
{
    return stage_obj_point(&st->objects[st->lines[line].object], st->verts[st->lines[line].v0 + i].pos);
}

Vec2 stage_line_p0(const Stage *st, s32 line) { return stage_line_vert(st, line, 0); }
Vec2 stage_line_p1(const Stage *st, s32 line) { return stage_line_vert(st, line, st->lines[line].nverts - 1); }

Vec2 stage_line_end(const Stage *st, s32 line, bool high)
{
    Vec2 a = stage_line_p0(st, line), b = stage_line_p1(st, line);
    bool vertical = st->lines[line].kind == SM_LINE_FLOOR || st->lines[line].kind == SM_LINE_CEIL;
    f32 ca = vertical ? a.x : a.y, cb = vertical ? b.x : b.y;
    bool first = high ? (cb < ca) : (ca < cb);
    return first ? a : b;
}

void stage_finalize(Stage *st)
{
    for (s32 l = 0; l < st->nlines; l++) {
        StageLine *ln = &st->lines[l];
        bool vertical = ln->kind == SM_LINE_FLOOR || ln->kind == SM_LINE_CEIL;
        for (s32 i = 0; i < ln->nverts; i++) {
            Vec2 p = st->verts[ln->v0 + i].pos;
            f32 c = vertical ? p.y : p.x;
            if (i == 0 || c < ln->lo) ln->lo = c;
            if (i == 0 || c > ln->hi) ln->hi = c;
        }
    }
}

// The unit box of a piece slot (sm_stage.h): x in [-0.5, 0.5], y in [0, 1], each line stored low end first.
void stage_add_pieces(Stage *st, f32 k)
{
    if (st->npieces) return;
    static const f32 box[SM_PIECE_LINES][4] = {
        [SM_PL_TOP] = { -0.5F, 1.0F, 0.5F, 1.0F },
        [SM_PL_LWALL] = { -0.5F, 0.0F, -0.5F, 1.0F },
        [SM_PL_RWALL] = { 0.5F, 0.0F, 0.5F, 1.0F },
        [SM_PL_CEIL] = { -0.5F, 0.0F, 0.5F, 0.0F },
    };
    static const u8 kind[SM_PIECE_LINES] = { SM_LINE_FLOOR, SM_LINE_LWALL, SM_LINE_RWALL, SM_LINE_CEIL };
    static const u8 obj[SM_PIECE_LINES] = { SM_PO_TOP, SM_PO_WALLS, SM_PO_WALLS, SM_PO_CEIL };
    // low end / high end neighbours: the top's ends turn down into the walls, the walls' bottoms into the ceiling
    static const s8 prev[SM_PIECE_LINES] = { SM_PL_LWALL, SM_PL_CEIL, SM_PL_CEIL, SM_PL_LWALL };
    static const s8 next[SM_PIECE_LINES] = { SM_PL_RWALL, SM_PL_TOP, SM_PL_TOP, SM_PL_RWALL };
    s32 l0 = st->nlines, v0 = st->nverts, n = SM_MAX_PIECES * SM_PIECE_LINES;
    st->lines = realloc(st->lines, sizeof *st->lines * (size_t)(l0 + n + 1));
    st->verts = realloc(st->verts, sizeof *st->verts * (size_t)(v0 + 2 * n + 1));
    StageObject *objs = calloc(SM_STAGE_OBJ_CAP, sizeof *objs);
    if (st->objects && st->nobjects) memcpy(objs, st->objects, sizeof *objs * (size_t)st->nobjects);
    free(st->objects);
    st->objects = objs;
    for (s32 i = st->nobjects; i < SM_STAGE_OBJ_CAP; i++) objs[i] = (StageObject){ .binding = -1, .flags = SM_OBJ_OFF };
    for (s32 p = 0; p < SM_MAX_PIECES; p++)
        for (s32 i = 0; i < SM_PIECE_LINES; i++) {
            s32 l = l0 + p * SM_PIECE_LINES + i, v = v0 + 2 * (p * SM_PIECE_LINES + i);
            memset(&st->verts[v], 0, 2 * sizeof *st->verts);
            st->verts[v].pos = (Vec2){ box[i][0] * k, box[i][1] * k };
            st->verts[v + 1].pos = (Vec2){ box[i][2] * k, box[i][3] * k };
            StageLine *ln = &st->lines[l];
            memset(ln, 0, sizeof *ln);
            ln->v0 = v;
            ln->nverts = 2;
            ln->kind = kind[i];
            ln->object = SM_PIECE_OBJ0 + p * SM_PIECE_OBJS + obj[i];
            ln->prev = l0 + p * SM_PIECE_LINES + prev[i];
            ln->next = l0 + p * SM_PIECE_LINES + next[i];
            bool fc = kind[i] == SM_LINE_FLOOR || kind[i] == SM_LINE_CEIL;
            f32 a = fc ? st->verts[v].pos.y : st->verts[v].pos.x, b = fc ? st->verts[v + 1].pos.y : st->verts[v + 1].pos.x;
            ln->lo = a < b ? a : b;
            ln->hi = a < b ? b : a;
        }
    st->piece_line0 = l0;
    st->npieces = SM_MAX_PIECES;
    st->nlines = l0 + n;
    st->nverts = v0 + 2 * n;
}
