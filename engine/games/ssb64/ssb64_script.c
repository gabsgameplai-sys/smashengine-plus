// ssb64_script.c — SSB64 motion scripts -> the core script VM (ARCHITECTURE §2.5).
//
// SSB64 motion scripts are streams of 32-bit words with the opcode in the top 6 bits
// (ref: ssb64 src/ft/ftmain.c:ftMainParseMotionEvent; opcode table in research/survey/ssb64.md §D).
// Flow control and script->code flags map to core ops. Gameplay ops the core doesn't know
// (jump counters, hitboxes, hurtbox states, throws) become SOP_GAME with the raw words, handled
// by the SSB64 module. The sound ops become SOP_GAME SSB64_SOP_SOUND, which only emit events
// (ssb64_sound.h); the effect and colour-animation ops become SSB64_SOP_EFFECT / _COLANIM, which also only
// emit events (ssb64_effect.h). The other cosmetic ops (rumble, model parts, afterimages) are dropped:
// they don't affect the sim, and their RNG draws aren't reproduced (§4.6); the model-part ops only mark the status
// (SSB64_SOP_PARTS) for the parts a later status keeps.
#include "ssb64_script.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Words per opcode (0..51).
static const u8 kWords[52] = {
    1, 1, 1, 5, 5, 1, 1, 2, 1, 1, 1, 1, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 4, 1, 1, 2, 1, 2, 1, 4, 4, 1, 1, 1, 1, 1, 1, 2, 1, 1, 1, 1, 1,
};

enum { EV_END = 0, EV_SYNCWAIT = 1, EV_ASYNCWAIT = 2, EV_SETFLAG0 = 21, EV_SETFLAG3 = 24, EV_AIRJUMPADD = 25,
       EV_AIRJUMPMAX = 26, EV_LOOPBEGIN = 32, EV_LOOPEND = 33, EV_SUBROUTINE = 34, EV_RETURN = 35, EV_GOTO = 36,
       EV_PAUSE = 37, EV_PARALLEL = 46, EV_SLOPECONTOUR = 47, EV_SETDAMAGETHROWN = 13 };

// A script word's bytes from the loader arena. NULL: none (the run ends).
static DataPtr src_data(vaddr32 v)
{
    return ssb64_data(v);
}

typedef struct Buf { u32 *w; u32 n, cap; } Buf;

static void put(Buf *b, u32 v)
{
    if (b->n == b->cap) { b->cap = b->cap ? b->cap * 2 : 64; b->w = realloc(b->w, sizeof *b->w * b->cap); }
    b->w[b->n++] = v;
}

static u32 fbits(f32 f) { u32 u; memcpy(&u, &f, 4); return u; }

// Map from a source vaddr to the IR word index where its translation starts.
typedef struct Map { vaddr32 *src; u32 *dst; u32 n, cap; } Map;

static long map_find(const Map *m, vaddr32 v)
{
    for (u32 i = 0; i < m->n; i++) if (m->src[i] == v) return m->dst[i];
    return -1;
}

static void map_add(Map *m, vaddr32 v, u32 d)
{
    if (m->n == m->cap) {
        m->cap = m->cap ? m->cap * 2 : 32;
        m->src = realloc(m->src, sizeof *m->src * m->cap);
        m->dst = realloc(m->dst, sizeof *m->dst * m->cap);
    }
    m->src[m->n] = v;
    m->dst[m->n] = d;
    m->n++;
}

// Fix-up: IR word at `at` must hold the IR index of source address `target`.
typedef struct Fix { u32 at; vaddr32 target; } Fix;

const Script *ssb64_script_translate(vaddr32 entry, const char *name, vaddr32 file_base)
{
    Buf out = { 0 };
    Map map = { 0 };
    Fix *fixes = NULL;
    u32 nfix = 0, capfix = 0;
    vaddr32 todo[256];
    int ntodo = 0;
    todo[ntodo++] = entry;

    while (ntodo) {
        vaddr32 pc = todo[--ntodo];
        if (map_find(&map, pc) >= 0) continue;
        // Translate a straight-line run until End/Return/Goto.
        for (int guard = 0; guard < 4096; guard++) {
            long seen = map_find(&map, pc);
            if (seen >= 0) {   // joined already-translated code: jump there
                put(&out, SM_SCRIPT_HDR(SOP_GOTO, 1));
                put(&out, (u32)seen);
                break;
            }
            map_add(&map, pc, out.n);
            DataPtr p = src_data(pc);
            if (!p) { put(&out, SM_SCRIPT_HDR(SOP_END, 0)); break; }
            u32 w = be_u32(p);
            u32 op = w >> 26, value = w & 0x3FFFFFF;
            if (op >= 52) { fprintf(stderr, "ssb64: bad motion op %u at %08x (%s)\n", op, pc, name); put(&out, SM_SCRIPT_HDR(SOP_END, 0)); break; }
            u32 nw = kWords[op];
            int stop = 0;

            switch (op) {
            case EV_END:
                put(&out, SM_SCRIPT_HDR(SOP_END, 0));
                stop = 1;
                break;
            case EV_SYNCWAIT:
                put(&out, SM_SCRIPT_HDR(SOP_WAIT_REL, 1));
                put(&out, fbits((f32)value));
                break;
            case EV_ASYNCWAIT:
                put(&out, SM_SCRIPT_HDR(SOP_WAIT_ABS, 1));
                put(&out, fbits((f32)value));
                break;
            case EV_LOOPBEGIN:
                put(&out, SM_SCRIPT_HDR(SOP_LOOP_BEGIN, 1));
                put(&out, value);
                break;
            case EV_LOOPEND:
                put(&out, SM_SCRIPT_HDR(SOP_LOOP_END, 0));
                break;
            case EV_RETURN:
                put(&out, SM_SCRIPT_HDR(SOP_RETURN, 0));
                stop = 1;
                break;
            case EV_PAUSE:
                put(&out, SM_SCRIPT_HDR(SOP_WAIT_LOOP, 0));
                break;
            case EV_SUBROUTINE:
            case EV_GOTO:
            case EV_PARALLEL: {
                vaddr32 target = be_u32(p + 4);
                if (op == EV_PARALLEL) {
                    put(&out, SM_SCRIPT_HDR(SOP_GAME, 2));
                    put(&out, SSB64_SOP_PARALLEL);
                } else {
                    put(&out, SM_SCRIPT_HDR(op == EV_SUBROUTINE ? SOP_CALL : SOP_GOTO, 1));
                }
                if (nfix == capfix) { capfix = capfix ? capfix * 2 : 16; fixes = realloc(fixes, sizeof *fixes * capfix); }
                fixes[nfix].at = out.n;
                fixes[nfix].target = target;
                nfix++;
                put(&out, 0);
                if (ntodo < (int)(sizeof todo / sizeof *todo)) todo[ntodo++] = target;
                if (op == EV_GOTO) stop = 1;
                break;
            }
            case EV_SETDAMAGETHROWN: {
                // The subroutines of the thrower's kind, for both throw directions: the kinds this
                // engine has (nFTKindMario .. nFTKindNess), of the table's 27.
                vaddr32 table = be_u32(p + 4);
                put(&out, SM_SCRIPT_HDR(SOP_GAME, 1 + 24));
                put(&out, SSB64_SOP_DAMAGE_THROWN);
                for (int sid = 0; sid < 2; sid++)
                    for (int k = 0; k < 12; k++) {
                        DataPtr tp = table ? src_data(table) : NULL;
                        vaddr32 target = tp ? be_u32(tp + (u32)(sid * 27 + k) * 4u) : 0;
                        if (!target) { put(&out, SSB64_SCRIPT_NONE); continue; }
                        if (nfix == capfix) { capfix = capfix ? capfix * 2 : 16; fixes = realloc(fixes, sizeof *fixes * capfix); }
                        fixes[nfix].at = out.n;
                        fixes[nfix].target = target;
                        nfix++;
                        put(&out, 0);
                        if (ntodo < (int)(sizeof todo / sizeof *todo)) todo[ntodo++] = target;
                    }
                break;
            }
            default:
                if (op >= EV_SETFLAG0 && op <= EV_SETFLAG3) {
                    put(&out, SM_SCRIPT_HDR(SOP_SET_FLAG, 3));
                    put(&out, op - EV_SETFLAG0);
                    put(&out, value);
                    put(&out, op - EV_SETFLAG0 < 3 ? 1 : 0); // flags 0-2 are skipped in fast-forward
                    // the value for the effect code that polls the flags (cosmetic: events only)
                    put(&out, SM_SCRIPT_HDR(SOP_GAME, 4));
                    put(&out, SSB64_SOP_FLAG);
                    put(&out, op - EV_SETFLAG0);
                    put(&out, value);
                    put(&out, op - EV_SETFLAG0 < 3 ? 1 : 0);
                } else if (op == EV_AIRJUMPADD || op == EV_AIRJUMPMAX || op == EV_SLOPECONTOUR ||
                           (op >= 3 && op <= 12) || (op >= 27 && op <= 31)) {
                    // Gameplay op: pass the raw words through to the SSB64 module.
                    // The hit-value events (MakeAttackColl[Scaled] 3/4, SetAttackColl Offset/Damage/Size 7-9, SetThrow 12) carry one
                    // more word, the event's byte offset in its file (the throw's: the FTThrowHitDesc's), which names the event's
                    // arguments for lab mode (ssb64_tune.h); SSB64_MOVE_NO_OFFSET when it lies outside the file the script is in.
                    const bool tuned = (op >= 3 && op <= 4) || (op >= 7 && op <= 9) || op == 12;
                    put(&out, SM_SCRIPT_HDR(SOP_GAME, 1 + nw + (tuned ? 1 : 0)));
                    put(&out, SSB64_SOP_RAW);
                    for (u32 i = 0; i < nw; i++) put(&out, be_u32(p + 4 * i));
                    if (tuned) {
                        vaddr32 at = op == 12 ? be_u32(p + 4) : pc;
                        put(&out, file_base && at >= file_base && at - file_base < (1u << 20) ? at - file_base : 0xFFFFFFFFu);
                    }
                } else if (op >= 14 && op <= 20) {
                    // Sound ops: cosmetic, they only emit events (ssb64_sound.c).
                    put(&out, SM_SCRIPT_HDR(SOP_GAME, 2));
                    put(&out, SSB64_SOP_SOUND);
                    put(&out, w);
                } else if (op == 38 || op == 39) {
                    // MakeEffect / MakeEffectItemHold: cosmetic, they only emit events (ssb64_effect.h)
                    put(&out, SM_SCRIPT_HDR(SOP_GAME, 5));
                    put(&out, SSB64_SOP_EFFECT);
                    for (u32 i = 0; i < 4; i++) put(&out, be_u32(p + 4 * i));
                } else if (op == 44 || op == 45) {
                    // SetColAnim / ResetColAnim: cosmetic, events only (the colour animation's effects)
                    put(&out, SM_SCRIPT_HDR(SOP_GAME, 2));
                    put(&out, SSB64_SOP_COLANIM);
                    put(&out, w);
                } else if (op >= 40 && op <= 43) {
                    // SetModelPart / ResetModelPartAll / HideModelPartAll / SetTexturePart: cosmetic, marks the status
                    put(&out, SM_SCRIPT_HDR(SOP_GAME, 2));
                    put(&out, SSB64_SOP_PARTS);
                    put(&out, w);
                } else if (op == 51) {
                    // SetAfterImage: cosmetic, events only (the sword trail, ssb64_effect.h SSB64_EV_AFTERIMAGE)
                    put(&out, SM_SCRIPT_HDR(SOP_GAME, 2));
                    put(&out, SSB64_SOP_AFTERIMAGE);
                    put(&out, w);
                }
                // else: cosmetic, dropped
                break;
            }
            pc += 4 * nw;
            if (stop) break;
        }
    }
    for (u32 i = 0; i < nfix; i++) {
        long d = map_find(&map, fixes[i].target);
        out.w[fixes[i].at] = d >= 0 ? (u32)d : 0;
    }
    free(fixes);
    free(map.src);
    free(map.dst);

    Script *s = calloc(1, sizeof *s);
    s->name = name;
    s->nwords = out.n;
    s->words = out.w;
    return s;
}
