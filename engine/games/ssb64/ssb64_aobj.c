// ssb64_aobj.c — the AObjEvent32 animation streams (see ssb64_aobj.h).
#include "ssb64_aobj.h"

#include <string.h>

static u32 rd32(const GbiMem *m, u32 v)
{
    const u8 *p = gbi_ptr(m, v, 4);
    return p ? be_u32(p) : 0;
}

void ssb64_am_init(AMach *a, u32 script, bool mat)
{
    memset(a, 0, sizeof *a);
    a->pc = script;
    a->wait = script ? ANIM_CHANGED : ANIM_NULL;
    a->mat = mat;
    a->speed = 1.0F;
}

static f32 fword(const GbiMem *m, u32 v)
{
    u32 u = rd32(m, v);
    f32 f;
    memcpy(&f, &u, 4);
    return f;
}

// ref: src/sys/objanim.c:gcParseDObjAnimJoint / gcParseMObjMatAnimJoint (anim_speed 1)
static void am_parse(const GbiMem *m, AMach *a)
{
    if (a->wait == ANIM_NULL) return;
    if (a->wait == ANIM_CHANGED) {
        a->wait = -a->frame;
    } else {
        a->wait -= a->speed;
        a->frame += a->speed;
        if (a->wait > 0.0F) return;
    }
    for (int guard = 0; guard < 1024; guard++) {
        if (!a->pc) {
            for (int i = 0; i < AM_TRACKS; i++)
                if (a->t[i].kind != AK_NONE) a->t[i].len += a->speed + a->wait;
            a->frame = a->wait;
            a->wait = ANIM_END;
            return;
        }
        u32 w = rd32(m, a->pc), op = w >> 25, flags = (w >> 15) & 0x3FF;
        f32 payload = (f32)(w & 0x7FFF);
        a->pc += 4;
        bool ext = a->mat && op >= 18 && op <= 21;
        AObjT *tr = ext ? &a->t[10] : a->t;
        int ntr = ext ? 5 : 10;
        switch (op) {
        case 3: case 4: case 5: case 6: case 8: case 9: case 10: case 11: case 18: case 19: case 20: case 21:
            if ((op >= 18 && !a->mat)) break;
            for (int i = 0; i < ntr && flags; i++, flags >>= 1) {
                if (!(flags & 1)) continue;
                AObjT *t = &tr[i];
                t->used = 1;
                t->vb = t->vt;
                t->vt = fword(m, a->pc);
                a->pc += 4;
                switch (op) {
                case 3: case 4: case 20: case 21:        // SetVal(Block), SetExtVal(Block): linear
                    t->kind = AK_LINEAR;
                    if (ext) {
                        if (payload != 0.0F) t->linv = 1.0F / payload;
                    } else {
                        if (payload != 0.0F) t->rb = (t->vt - t->vb) / payload;
                        t->rt = 0.0F;
                    }
                    break;
                case 5: case 6:                          // SetValRate(Block): cubic toward a rate
                    t->rb = t->rt;
                    t->rt = fword(m, a->pc);
                    a->pc += 4;
                    t->kind = AK_CUBIC;
                    if (payload != 0.0F) t->linv = 1.0F / payload;
                    break;
                case 8: case 9:                          // SetVal0Rate(Block): cubic to rest
                    t->rb = t->rt;
                    t->rt = 0.0F;
                    t->kind = AK_CUBIC;
                    if (payload != 0.0F) t->linv = 1.0F / payload;
                    break;
                default:                                 // SetValAfter(Block), SetExtValAfter(Block): a step
                    t->kind = AK_STEP;
                    t->linv = payload;
                    if (!ext) t->rt = 0.0F;
                    break;
                }
                t->len = -a->wait - a->speed;
            }
            if (op == 3 || op == 5 || op == 8 || op == 10 || op == 18 || op == 20) a->wait += payload;
            break;
        case 7:                                          // SetTargetRate
            for (int i = 0; i < 10 && flags; i++, flags >>= 1)
                if (flags & 1) a->t[i].used = 1, a->t[i].rt = fword(m, a->pc), a->pc += 4;
            break;
        case 2: a->wait += payload; break;               // Wait
        case 14: a->pc = rd32(m, a->pc); a->frame = -a->wait; break;   // SetAnim
        case 1: a->pc = rd32(m, a->pc); break;           // Jump
        case 12:                                         // add to the tracks' lengths
            for (int i = 0; i < 10 && flags; i++, flags >>= 1)
                if (flags & 1) a->t[i].len += payload;
            break;
        case 13: a->pc += 4; break;                      // SetInterp: a path we don't play (TraI)
        case 0:                                          // End
            for (int i = 0; i < AM_TRACKS; i++)
                if (a->t[i].kind != AK_NONE) a->t[i].len += a->speed + a->wait;
            a->frame = a->wait;
            a->wait = ANIM_END;
            return;
        case 15: a->dflags = (u16)flags; a->wait += payload; break;   // SetFlags (dobj->flags)
        case 16: a->wait += payload; break;              // the owner's callback
        case 17:                                         // the owner's callback with values
            a->wait += payload;
            for (int i = 4; i < 14 && flags; i++, flags >>= 1)
                if (flags & 1) a->pc += 4;
            break;
        case 22:                                         // MObj: raw words per flag
            a->wait = payload;
            for (int i = 0; i < 5; i++)
                if (flags & (1u << i)) a->pc += 4;
            break;
        default: break;
        }
        if (a->wait > 0.0F) return;
    }
    a->wait = ANIM_NULL;   // a stream that never waits: stop it
}

// A track's value where its interpolation stands now (after the frame's play), without advancing it.
bool ssb64_am_value(const AMach *a, int i, f32 *v)
{
    const AObjT *t = &a->t[i];
    switch (t->kind) {
    case AK_LINEAR: *v = t->vb + t->len * t->rb; return true;
    case AK_CUBIC: {
        f32 li2 = t->linv * t->linv, l2 = t->len * t->len, f18 = t->linv * l2, f14 = t->len * l2 * li2;
        f32 f20 = 2.0F * f14 * t->linv, f22 = 3.0F * l2 * li2, f24 = f14 - f18;
        *v = t->vb * ((f20 - f22) + 1.0F) + t->vt * (f22 - f20) + t->rb * ((f24 - f18) + t->len) + t->rt * f24;
        return true;
    }
    case AK_STEP: *v = t->linv <= t->len ? t->vt : t->vb; return true;
    default: return false;
    }
}

// One gcPlayAnimAll frame of a stream: parse, then advance the tracks (gcPlay*: length += speed).
void ssb64_am_step(const GbiMem *m, AMach *a)
{
    am_parse(m, a);
    if (a->wait == ANIM_NULL) return;
    for (int i = 0; i < AM_TRACKS; i++)
        if (a->t[i].kind != AK_NONE && a->wait != ANIM_END) a->t[i].len += a->speed;
    if (a->wait == ANIM_END) a->wait = ANIM_NULL;
}

void ssb64_am_color(const AMach *a, int i, u8 out[4])
{
    // ref: src/sys/objanim.c:gcPlayMObjMatAnim (the colour tracks: each channel interpolated linearly, or
    // a step), the values held as packed RGBA in the AObj's float slots
    const AObjT *t = &a->t[i];
    u32 b, e;
    memcpy(&b, &t->vb, 4);
    memcpy(&e, &t->vt, 4);
    f32 k = t->kind == AK_STEP ? (t->linv <= t->len ? 1.0F : 0.0F) : t->len * t->linv;
    if (k < 0.0F) k = 0.0F;
    if (k > 1.0F) k = 1.0F;
    for (int c = 0; c < 4; c++) {
        f32 x = (f32)((b >> (24 - 8 * c)) & 0xFF) * (1.0F - k) + (f32)((e >> (24 - 8 * c)) & 0xFF) * k;
        out[c] = (u8)(x + 0.5F);
    }
}
