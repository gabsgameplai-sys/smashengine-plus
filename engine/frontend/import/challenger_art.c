// challenger_art.c — see challenger_art.h.
#include "challenger_art.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_trophy.h"
#include "sm_hit.h"

#define SS 4              // supersamples a side (the game's masks have soft 4-bit edges)
#define CARD_TRIS 8u      // a draw this small is one of the trophy's glow cards (two quads, both sides), not a body part

// His first trophy: hovering, the wings open (the second one throws his chain).
const ChallengerPose kChallengerTabuu = { "Taboo", -1.5708F, 1.40F, 0.68F, 0.28F };
const ChallengerPose kChallengerTabuuTile = { "Taboo", -1.5708F, 1.25F, 0.58F, 0.39F };

typedef struct P2 { f32 x, y; } P2;

static void fill(u8 *cov, s32 w, s32 h, P2 a, P2 b, P2 c)
{
    const f32 area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    if (area == 0.0F) return;
    if (area < 0.0F) {   // (a mask has no back faces)
        P2 t = b;
        b = c, c = t;
    }
    s32 x0 = (s32)floorf(fminf(a.x, fminf(b.x, c.x))), x1 = (s32)ceilf(fmaxf(a.x, fmaxf(b.x, c.x)));
    s32 y0 = (s32)floorf(fminf(a.y, fminf(b.y, c.y))), y1 = (s32)ceilf(fmaxf(a.y, fmaxf(b.y, c.y)));
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > w) x1 = w;
    if (y1 > h) y1 = h;
    for (s32 y = y0; y < y1; y++)
        for (s32 x = x0; x < x1; x++) {
            const f32 px = (f32)x + 0.5F, py = (f32)y + 0.5F;
            if ((b.x - a.x) * (py - a.y) - (b.y - a.y) * (px - a.x) >= 0.0F && (c.x - b.x) * (py - b.y) - (c.y - b.y) * (px - b.x) >= 0.0F &&
                (a.x - c.x) * (py - c.y) - (a.y - c.y) * (px - c.x) >= 0.0F)
                cov[(size_t)y * (size_t)w + (size_t)x] = 1;
        }
}

bool challenger_silhouette(const ChallengerPose *pose, u16 w, u16 h, RmImage *out)
{
    memset(out, 0, sizeof *out);
    if (!w || !h) return false;
    BrawlArticleModel m;
    if (!brawl_trophy_model_load(&m, pose->file)) return false;
    RmMtx34 *world = malloc(sizeof *world * RM_MAX_BONES);
    Mat43 *pal = malloc(sizeof *pal * RM_MAX_BONES);
    u32 *parts = malloc(sizeof *parts * (m.mdl.ndraws + 1u));
    P2 *pt = malloc(sizeof *pt * (m.rm.nv + 1u));
    const s32 W = w * SS, H = h * SS;
    u8 *cov = calloc((size_t)W * (size_t)H, 1), *px = malloc((size_t)w * h * 4);
    bool ok = world && pal && parts && pt && cov && px && m.mdl.nbones <= RM_MAX_BONES && m.mdl.skin.nslots <= RM_MAX_BONES;
    if (ok) {
        for (u32 b = 0; b < m.mdl.nbones; b++) world[b] = m.mdl.bone[b].bind;
        brawl_article_model_palette(&m, world, pal);
        const u32 np = brawl_article_model_parts(&m, parts);
        const f32 cy = cosf(pose->yaw), sy = sinf(pose->yaw);
        P2 lo = { 1e30F, 1e30F }, hi = { -1e30F, -1e30F };
        for (s32 pass = 0; pass < 2; pass++) {
            const f32 k = pass ? fminf((f32)W / (hi.x - lo.x), (f32)H / (hi.y - lo.y)) * pose->zoom : 1.0F;
            const f32 ox = (f32)W * pose->cx - (lo.x + hi.x) * 0.5F * k, oy = (f32)H * pose->cy + (lo.y + hi.y) * 0.5F * k;
            for (u32 i = 0; i < np; i++) {
                const RmPart *p = &m.rm.p[parts[i]];
                for (u32 d = p->first_draw; d < p->first_draw + p->ndraws; d++) {
                    const RmDraw *dr = &m.rm.d[d];
                    if (dr->count <= CARD_TRIS * 3u) continue;
                    for (u32 v = dr->first; v < dr->first + dr->count; v++) {
                        const RmVertex *x = &m.rm.v[v];
                        const Vec3 q = mat43_apply(&pal[x->bone < m.mdl.skin.nslots ? x->bone : 0], (Vec3){ x->pos[0], x->pos[1], x->pos[2] });
                        pt[v] = (P2){ cy * q.x + sy * q.z, q.y };
                        if (!pass) lo.x = fminf(lo.x, pt[v].x), lo.y = fminf(lo.y, pt[v].y), hi.x = fmaxf(hi.x, pt[v].x), hi.y = fmaxf(hi.y, pt[v].y);
                        else pt[v] = (P2){ ox + pt[v].x * k, oy - pt[v].y * k };
                    }
                    for (u32 v = dr->first; pass && v + 2 < dr->first + dr->count; v += 3) fill(cov, W, H, pt[v], pt[v + 1], pt[v + 2]);
                }
            }
            if (!(hi.x > lo.x) || !(hi.y > lo.y)) {
                ok = false;
                break;
            }
        }
    }
    if (ok) {
        for (s32 y = 0; y < h; y++)
            for (s32 x = 0; x < w; x++) {
                u32 n = 0;
                for (s32 j = 0; j < SS; j++)
                    for (s32 i = 0; i < SS; i++) n += cov[(size_t)(y * SS + j) * (size_t)W + (size_t)(x * SS + i)];
                memset(px + ((size_t)y * w + (size_t)x) * 4, (int)(n * 255u / (SS * SS)), 4);
            }
        *out = (RmImage){ w, h, px };
        px = NULL;
    }
    free(world), free(pal), free(parts), free(pt), free(cov), free(px);
    brawl_article_model_free(&m);
    return ok;
}
