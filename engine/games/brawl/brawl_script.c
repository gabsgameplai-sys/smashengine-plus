// brawl_script.c — Brawl PSA events -> the core script VM (see brawl_script.h).
#include "brawl_script.h"

#include <stdlib.h>
#include <string.h>

#include "gen/brawl_data.h"

#define FADEF00D 0xFADEF00Du
#define FADE0D8A 0xFADE0D8Au
#define MAX_DEPTH 32

// --- dictionary ----------------------------------------------------------------------------------

static const BrawlEventInfo *dict_find(u32 id)
{
    int lo = 0, hi = BRAWL_NEVENTS - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (kBrawlEvents[mid].id == id) return &kBrawlEvents[mid];
        if (kBrawlEvents[mid].id < id) lo = mid + 1;
        else hi = mid - 1;
    }
    return NULL;
}

bool brawl_event_known(u32 event, bool *argc_ok)
{
    u32 id = event & 0xFFFFFF00u;
    if (dict_find(id)) { if (argc_ok) *argc_ok = true; return true; }
    if (argc_ok) *argc_ok = false;
    for (int i = 0; i < BRAWL_NEVENTS; i++)
        if ((kBrawlEvents[i].id & 0xFFFF0000u) == (id & 0xFFFF0000u)) return true;
    return false;
}

const char *brawl_event_name(u32 event)
{
    const BrawlEventInfo *e = dict_find(event & 0xFFFFFF00u);
    if (e) return e->name;
    for (int i = 0; i < BRAWL_NEVENTS; i++)
        if ((kBrawlEvents[i].id & 0xFFFF0000u) == (event & 0xFFFF0000u)) return kBrawlEvents[i].name;
    return "?";
}

// --- classification ------------------------------------------------------------------------------

static u32 classify(u32 module, u32 code)
{
    switch (module) {
    case 0x02: return BRAWL_SOP_INTERRUPT;
    case 0x04: return BRAWL_SOP_MOTION;
    case 0x05: return BRAWL_SOP_POSTURE;
    case 0x06:
        switch (code) {
        case 0x00: case 0x15: case 0x2B: return BRAWL_SOP_HITBOX;
        case 0x01: case 0x02: case 0x03: case 0x04: case 0x14: case 0x1B: return BRAWL_SOP_HITBOX_MOD;
        case 0x0A: case 0x0C: case 0x0D: case 0x0E: case 0x0F: return BRAWL_SOP_GRAB;
        case 0x05: case 0x06: case 0x08: return BRAWL_SOP_HURTBOX;
        default: return BRAWL_SOP_COLLISION;
        }
    case 0x07: return (code == 0x07 || code == 0x0B) ? BRAWL_SOP_COSMETIC : BRAWL_SOP_CONTROLLER;
    case 0x08: return BRAWL_SOP_GROUND;
    case 0x0A: case 0x0B: case 0x11: case 0x14: case 0x1A: case 0x21: return BRAWL_SOP_COSMETIC;
    case 0x0C:
        // voice clips: 0C 0B low voice, 0C 19 damage voice, 0C 1D ottotto, 0C 1F eating
        return (code == 0x0B || code == 0x19 || code == 0x1D || code == 0x1F) ? BRAWL_SOP_COSMETIC : BRAWL_SOP_FIGHTER;
    case 0x0D: return BRAWL_SOP_THREAD;
    case 0x0E: case 0x17: return BRAWL_SOP_KINETIC;
    case 0x10: return BRAWL_SOP_ARTICLE;
    case 0x12: return BRAWL_SOP_VARIABLE;
    case 0x18: return BRAWL_SOP_SLOPE;
    case 0x1E: return BRAWL_SOP_DAMAGE;
    case 0x1F: return BRAWL_SOP_ITEM;
    case 0x64: return BRAWL_SOP_IASA;
    default: return BRAWL_SOP_OTHER;
    }
}

// --- output buffer, labels -----------------------------------------------------------------------

typedef struct Buf { u32 *w; u32 n, cap; } Buf;

static void put(Buf *b, u32 v)
{
    if (b->n == b->cap) { b->cap = b->cap ? b->cap * 2 : 128; b->w = realloc(b->w, sizeof *b->w * b->cap); }
    b->w[b->n++] = v;
}

static u32 fbits(f32 f) { u32 u; memcpy(&u, &f, 4); return u; }

// A list of IR word positions waiting for the same label.
typedef struct Pend { u32 at[64]; int n; } Pend;

static void pend_add(Pend *p, u32 at, BrawlScriptDiag *d)
{
    if (p->n < 64) p->at[p->n++] = at;
    else d->unbalanced++;
}

static void pend_resolve(Buf *b, Pend *p, u32 target)
{
    for (int i = 0; i < p->n; i++) b->w[p->at[i]] = target;
    p->n = 0;
}

// Translated addresses and cross-run fixups.
typedef struct Map { DataAddr *src; u32 *dst; u32 n, cap; } Map;

static long map_find(const Map *m, DataAddr v)
{
    for (u32 i = 0; i < m->n; i++) if (m->src[i] == v) return m->dst[i];
    return -1;
}

static void map_add(Map *m, DataAddr v, u32 d)
{
    if (m->n == m->cap) {
        m->cap = m->cap ? m->cap * 2 : 64;
        m->src = realloc(m->src, sizeof *m->src * m->cap);
        m->dst = realloc(m->dst, sizeof *m->dst * m->cap);
    }
    m->src[m->n] = v;
    m->dst[m->n] = d;
    m->n++;
}

typedef struct Todo { DataAddr at; const BrawlMoveset *ms; } Todo;

typedef struct Tx {
    const BrawlScriptCtx *ctx;
    BrawlScriptDiag *d;
    Buf out;
    Map map;
    struct { u32 at; DataAddr target; } *fix;
    u32 nfix, capfix;
    Todo *todo;
    int ntodo, captodo;
} Tx;

static void push_todo(Tx *t, DataAddr at, const BrawlMoveset *ms)
{
    if (t->ntodo == t->captodo) {
        t->captodo = t->captodo ? t->captodo * 2 : 64;
        t->todo = realloc(t->todo, sizeof *t->todo * (size_t)t->captodo);
    }
    t->todo[t->ntodo++] = (Todo){ at, ms };
}

static void want(Tx *t, u32 ir_pos, DataAddr target, const BrawlMoveset *ms)
{
    if (t->nfix == t->capfix) {
        t->capfix = t->capfix ? t->capfix * 2 : 32;
        t->fix = realloc(t->fix, sizeof *t->fix * t->capfix);
    }
    t->fix[t->nfix].at = ir_pos;
    t->fix[t->nfix].target = target;
    t->nfix++;
    push_todo(t, target, ms);
}

static void bad(BrawlScriptDiag *d, DataAddr at, u32 ev)
{
    if (!d->first_bad_at) { d->first_bad_at = at; d->first_bad_event = ev; }
}

static const BrawlMoveset *block_owner(const BrawlScriptCtx *ctx, const BrawlMoveset *ms,
                                       DataAddr addr, u32 bytes)
{
    if (ms && brawl_moveset_contains(ms, addr, bytes)) return ms;
    if (ctx->common && ctx->common != ms && brawl_moveset_contains(ctx->common, addr, bytes))
        return ctx->common;
    if (ctx->mod && ctx->mod->have && &ctx->mod->inj_ms != ms &&
        brawl_moveset_contains(&ctx->mod->inj_ms, addr, bytes))
        return &ctx->mod->inj_ms;
    return NULL;
}

// Resolve a script pointer or argument-block pointer stored in `raw` (an arena address, a raw
// offset, or a Wii address in the patched common moveset / injected block).
static bool resolve_addr(const BrawlScriptCtx *ctx, const BrawlMoveset *ms, u32 raw, u32 bytes,
                         DataAddr *out, const BrawlMoveset **out_ms)
{
    if (!raw) return false;
    const BrawlMoveset *o = block_owner(ctx, ms, raw, bytes);
    if (o) { *out = raw; *out_ms = o; return true; }
    if (ctx->mod && ctx->mod->have) {
        DataAddr mapped;
        const int reg = brawl_inject_lookup(ctx->mod, raw, bytes, &mapped);
        if (reg == 1 && ctx->common) { *out = mapped; *out_ms = ctx->common; return true; }
        if (reg == 2) { *out = mapped; *out_ms = &ctx->mod->inj_ms; return true; }
    }
    if (raw < ms->data_size) { *out = ms->data + raw; *out_ms = ms; return true; }
    return false;
}

// A pointer argument: the script address it designates, and the archive it lives in.
static bool resolve_ptr(Tx *t, const BrawlMoveset *ms, DataAddr value_word, u32 v, DataAddr *out,
                        const BrawlMoveset **out_ms)
{
    const char *ext = brawl_moveset_external_at(ms, value_word);
    if (ext) {
        DataAddr s = t->ctx->common ? brawl_moveset_section(t->ctx->common, ext) : 0;
        if (!s) { t->d->external_unresolved++; return false; }
        t->d->external_calls++;
        *out = s;
        *out_ms = t->ctx->common;
        return true;
    }
    // An arena address into any loaded moveset (the mod's injected scripts point into the common
    // moveset's relocated tables, and common scripts point into the injected block).
    const BrawlMoveset *owner = block_owner(t->ctx, ms, v, 8);
    if (owner) { *out = v; *out_ms = owner; return true; }
    if (t->ctx->mod && t->ctx->mod->have) {
        DataAddr mapped;
        const int reg = brawl_inject_lookup(t->ctx->mod, v, 8, &mapped);
        if (reg == 1 && t->ctx->common) { *out = mapped; *out_ms = t->ctx->common; return true; }
        if (reg == 2) { *out = mapped; *out_ms = &t->ctx->mod->inj_ms; return true; }
    }
    if (v && v < ms->data_size) { *out = ms->data + v; *out_ms = ms; return true; }   // unrelocated offset
    return false;
}

static void tally(const BrawlScriptCtx *ctx, u32 ev)
{
    BrawlUnknownTally *u = ctx->tally;
    if (!u) return;
    u32 id = ev & 0xFFFFFF00u;
    for (u32 i = 0; i < u->n; i++)
        if (u->e[i].event == id) { u->e[i].count++; return; }
    if (u->n < sizeof u->e / sizeof *u->e) {
        u->e[u->n].event = id;
        u->e[u->n].count = 1;
        strncpy(u->e[u->n].where, ctx->where ? ctx->where : "", sizeof u->e[u->n].where - 1);
        u->n++;
    }
}

// Emit a SOP_GAME op for event `ev` at `pc` with its arguments; returns the IR position of a2.
static u32 game(Tx *t, const BrawlMoveset *ms, DataAddr pc, u32 op, u32 ev, const u8 *args, u32 argc, DataAddr args_at)
{
    put(&t->out, SM_SCRIPT_HDR(SOP_GAME, 3 + 2 * argc));
    put(&t->out, op);
    put(&t->out, ev);
    u32 a2 = t->out.n;
    u32 src = BRAWL_NO_TARGET;   // (an op that never branches carries its event's source here; BRAWL_SRC_SLOT)
    const bool synth = t->ctx->mod && t->ctx->mod->have && ms == &t->ctx->mod->inj_ms;
    if (!synth && brawl_sop_has_src(op) && brawl_moveset_contains(ms, pc, 8) && (pc - ms->data) >> 3 <= BRAWL_SRC_SLOT)
        src = (pc - ms->data) >> 3 | (ms == t->ctx->common ? BRAWL_SRC_COMMON : 0);
    put(&t->out, src);
    for (u32 i = 0; i < argc; i++) {
        s32 type = be_s32(args + 8 * i);
        u32 v = be_u32(args + 8 * i + 4);
        put(&t->out, (u32)type);
        if (type == 2) {
            DataAddr tgt;
            const BrawlMoveset *tms;
            if (resolve_ptr(t, ms, args_at + 8 * i + 4, v, &tgt, &tms)) {
                put(&t->out, 0);
                want(t, t->out.n - 1, tgt, tms);
            } else {
                if (v == 0 || v == 0xFFFFFFFFu) t->d->null_targets++;
                else if (v >= 0x80000000u) t->d->ram_refs++;
                else { t->d->bad_ptrs++; bad(t->d, pc, ev); }
                put(&t->out, BRAWL_NO_TARGET);
            }
        } else if (op == BRAWL_SOP_THREAD && i == 1 && ((ev >> 16 & 0xFF) == 0x00 || (ev >> 16 & 0xFF) == 0x05)) {
            // a thread's body given as a plain value (a console-RAM address, a script that code patches inject):
            // translate it when it maps into the mod's injected/common memory
            DataAddr tgt;
            const BrawlMoveset *tms;
            if (resolve_ptr(t, ms, args_at + 8 * i + 4, v, &tgt, &tms)) {
                put(&t->out, 0);
                want(t, t->out.n - 1, tgt, tms);
            } else {
                if (v >= 0x80000000u) t->d->ram_refs++;
                else { t->d->bad_ptrs++; bad(t->d, pc, ev); }
                put(&t->out, BRAWL_NO_TARGET);
            }
        } else {
            put(&t->out, v);
        }
    }
    if (op < BRAWL_SOP_COUNT) t->d->op_count[op]++;
    if (op < 32 && (t->ctx->tally_ops >> op & 1) && brawl_event_known(ev, NULL)) tally(t->ctx, ev);
    return a2;
}

typedef struct Frame {
    int kind;          // 0 if, 1 switch, 2 loop
    bool chained;      // an Else If's nested If: closes with its parent
    int loop_depth;    // loops open when the If started
    u32 since;         // events since the If (for And/Or placement statistics)
    Pend skip;         // if: where a disabled branch goes; switch: next case; loop: breaks
    Pend end;          // switch: Breaks (to just after End Switch)
} Frame;

// Translate one straight-line run starting at pc.
static void run(Tx *t, DataAddr pc, const BrawlMoveset *ms)
{
    const DataArena *a = t->ctx->a;
    BrawlScriptDiag *d = t->d;
    Frame st[MAX_DEPTH];
    int depth = 0, loops = 0;
    for (int guard = 0; guard < 16384; guard++) {
        if (depth == 0) {
            long seen = map_find(&t->map, pc);
            if (seen >= 0 && guard > 0) {   // joined code translated already
                put(&t->out, SM_SCRIPT_HDR(SOP_GOTO, 1));
                put(&t->out, (u32)seen);
                return;
            }
        }
        if (map_find(&t->map, pc) < 0) map_add(&t->map, pc, t->out.n);
        if (!brawl_moveset_contains(ms, pc, 8)) {
            d->unterminated++;
            bad(d, pc, 0);
            break;
        }
        const u8 *e = data_ptr(a, pc);
        u32 ev = be_u32(e);
        DataAddr args_at = be_u32(e + 4);
        const u32 argc_ev = (ev >> 8) & 0xFF;
        if (ev == FADEF00D || ev == FADE0D8A) { d->fade++; pc += 8; continue; }
        if ((ev >> 16) == 0) {   // module 0 code 0 ends the script whatever the other bytes (brawllib_rs)
            // Loops / Ifs still open at the end: the script just stops there (seen in vanilla data).
            for (int i = depth - 1; i >= 0; i--) {
                d->open_at_end++;
                pend_resolve(&t->out, &st[i].skip, t->out.n);
                pend_resolve(&t->out, &st[i].end, t->out.n);
            }
            put(&t->out, SM_SCRIPT_HDR(SOP_RETURN, 0));
            return;
        }
        d->commands++;
        u32 module = ev >> 24, code = (ev >> 16) & 0xFF, argc = (ev >> 8) & 0xFF;
        bool argc_ok;
        if (!brawl_event_known(ev, &argc_ok)) { d->unknown++; tally(t->ctx, ev); }
        else if (!argc_ok) { d->argc_mismatch++; tally(t->ctx, ev); }
        const u8 *args = NULL;
        const BrawlMoveset *args_ms = ms;
        if (argc) {
            DataAddr mapped_args = args_at;
            if (!resolve_addr(t->ctx, ms, args_at, 8 * argc, &mapped_args, &args_ms)) {
                d->bad_args++;
                bad(d, pc, ev);
                argc = 0;   // decode it as an argument-less event
            } else {
                args_at = mapped_args;
                args = data_ptr(a, args_at);
                for (u32 i = 0; i < argc; i++)
                    if ((u32)be_s32(args + 8 * i) > 6) { d->bad_args++; bad(d, pc, ev); break; }
            }
        }
        for (int i = 0; i < depth; i++) st[i].since++;
        u32 fc = module << 8 | code;
        Frame *top = depth ? &st[depth - 1] : NULL;
        bool stop = false;
        switch (fc) {
        case 0x0001: case 0x0002: {   // timers
            if (argc == 0) break;      // 00 02 00: nop
            s32 type = be_s32(args), v = be_s32(args + 4);
            if (type == 1 || type == 0) {
                put(&t->out, SM_SCRIPT_HDR(fc == 1 ? SOP_WAIT_REL : SOP_WAIT_ABS, 1));
                put(&t->out, fbits(type == 1 ? (f32)v / 60000.0F : (f32)v));
            } else {
                game(t, ms, pc, BRAWL_SOP_WAIT_VAR, ev, args, argc, args_at);
            }
            break;
        }
        case 0x0004: {
            s32 n = argc ? be_s32(args + 4) : -1;
            put(&t->out, SM_SCRIPT_HDR(SOP_LOOP_BEGIN, 1));
            put(&t->out, n < 0 ? 0u : (u32)n);
            if (depth < MAX_DEPTH) { memset(&st[depth], 0, sizeof st[depth]); st[depth++].kind = 2; }
            loops++;
            break;
        }
        case 0x0005:
            put(&t->out, SM_SCRIPT_HDR(SOP_LOOP_END, 0));
            if (top && top->kind == 2) { pend_resolve(&t->out, &top->skip, t->out.n); depth--; }
            else d->unbalanced++;
            if (loops) loops--;
            break;
        case 0x0006: {   // Loop Break: leave the innermost loop
            int i = depth - 1;
            while (i >= 0 && st[i].kind != 2) i--;
            if (i < 0) { d->unbalanced++; break; }
            put(&t->out, SM_SCRIPT_HDR(SOP_LOOP_BREAK, 1));
            put(&t->out, 0);
            pend_add(&st[i].skip, t->out.n - 1, d);
            break;
        }
        case 0x0007: case 0x0009: {
            DataAddr tgt;
            const BrawlMoveset *tms;
            if (argc && resolve_ptr(t, ms, args_at + 4, be_u32(args + 4), &tgt, &tms)) {
                put(&t->out, SM_SCRIPT_HDR(fc == 7 ? SOP_CALL : SOP_GOTO, 1));
                put(&t->out, 0);
                want(t, t->out.n - 1, tgt, tms);
                if (fc == 9 && depth == 0) stop = true;
            } else {
                // Nowhere to go: a call is skipped, a goto stops the thread. NULL targets (vanilla
                // Samus/Zero Suit SquatWait: "Goto 0"; -1, which PSA editors write for "none") and
                // console-RAM targets (scripts that code patches inject) are
                // counted apart from real bad pointers; a RAM call is kept as BRAWL_SOP_RAM_REF.
                u32 v = argc ? be_u32(args + 4) : 0;
                if (v == 0 || v == 0xFFFFFFFFu) d->null_targets++;
                else if (v >= 0x80000000u) {
                    d->ram_refs++;
                    game(t, ms, pc, BRAWL_SOP_RAM_REF, ev, args, argc, args_at);
                } else { d->bad_ptrs++; bad(d, pc, ev); }
                if (fc == 9) {
                    put(&t->out, SM_SCRIPT_HDR(SOP_RETURN, 0));
                    if (depth == 0) stop = true;
                }
            }
            break;
        }
        case 0x0008:
            put(&t->out, SM_SCRIPT_HDR(SOP_RETURN, 0));
            if (depth == 0) stop = true;
            break;
        case 0x000A: case 0x000D: {   // If / Else If
            if (fc == 0x000D) {
                if (!top || top->kind != 0) { d->unbalanced++; game(t, ms, pc, BRAWL_SOP_IF, ev, args, argc, args_at); break; }
                put(&t->out, SM_SCRIPT_HDR(SOP_GOTO, 1));
                put(&t->out, 0);
                u32 g = t->out.n - 1;
                pend_resolve(&t->out, &top->skip, t->out.n);
                pend_add(&top->skip, g, d);
            }
            u32 a2 = game(t, ms, pc, BRAWL_SOP_IF, ev, args, argc, args_at);
            if (depth < MAX_DEPTH) {
                Frame *f = &st[depth++];
                memset(f, 0, sizeof *f);
                f->kind = 0;
                f->chained = fc == 0x000D;
                f->loop_depth = loops;
                pend_add(&f->skip, a2, d);
            } else d->unbalanced++;
            break;
        }
        case 0x000B: case 0x000C: {   // And / Or
            bool applies = top && top->kind == 0 && top->loop_depth == loops;
            if (applies && top->since > 1) d->and_or_late++;
            if (!applies) { game(t, ms, pc, fc == 0x000B ? BRAWL_SOP_AND : BRAWL_SOP_OR, ev, args, argc, args_at); break; }
            if (fc == 0x000B) {
                u32 a2 = game(t, ms, pc, BRAWL_SOP_AND, ev, args, argc, args_at);
                pend_add(&top->skip, a2, d);
            } else {
                put(&t->out, SM_SCRIPT_HDR(SOP_GOTO, 1));
                put(&t->out, 0);
                u32 over = t->out.n - 1;
                pend_resolve(&t->out, &top->skip, t->out.n);
                u32 a2 = game(t, ms, pc, BRAWL_SOP_OR, ev, args, argc, args_at);
                pend_add(&top->skip, a2, d);
                t->out.w[over] = t->out.n;
            }
            break;
        }
        case 0x000E:   // Else
            if (!top || top->kind != 0) { d->unbalanced++; break; }
            put(&t->out, SM_SCRIPT_HDR(SOP_GOTO, 1));
            put(&t->out, 0);
            {
                u32 g = t->out.n - 1;
                pend_resolve(&t->out, &top->skip, t->out.n);
                pend_add(&top->skip, g, d);
                top->since = 0;
            }
            break;
        case 0x000F:   // End If
            if (!top || top->kind != 0) { d->unbalanced++; break; }
            for (;;) {
                Frame *f = &st[--depth];
                pend_resolve(&t->out, &f->skip, t->out.n);
                if (!f->chained || depth == 0 || st[depth - 1].kind != 0) break;
            }
            break;
        case 0x0010:
            game(t, ms, pc, BRAWL_SOP_SWITCH, ev, args, argc, args_at);
            if (depth < MAX_DEPTH) { memset(&st[depth], 0, sizeof st[depth]); st[depth++].kind = 1; }
            break;
        case 0x0011: case 0x0012: {
            if (!top || top->kind != 1) { d->unbalanced++; game(t, ms, pc, fc == 0x11 ? BRAWL_SOP_CASE : BRAWL_SOP_DEFAULT, ev, args, argc, args_at); break; }
            pend_resolve(&t->out, &top->skip, t->out.n);
            u32 a2 = game(t, ms, pc, fc == 0x11 ? BRAWL_SOP_CASE : BRAWL_SOP_DEFAULT, ev, args, argc, args_at);
            if (fc == 0x11) pend_add(&top->skip, a2, d);
            break;
        }
        case 0x0013:
            if (top && top->kind == 1) pend_resolve(&t->out, &top->skip, t->out.n);
            else d->unbalanced++;
            game(t, ms, pc, BRAWL_SOP_END_SWITCH, ev, args, argc, args_at);
            if (top && top->kind == 1) { pend_resolve(&t->out, &top->end, t->out.n); depth--; }
            break;
        case 0x0101: {   // Loop Rest: a one-frame yield the module skips when the loop pass already waited
            u32 a2 = game(t, ms, pc, BRAWL_SOP_REST, ev, args, argc, args_at);
            put(&t->out, SM_SCRIPT_HDR(SOP_YIELD, 0));
            t->out.w[a2] = t->out.n;
            break;
        }
        case 0x0100:   // Loop Rest 1 for Goto: the thread rests until the motion loops (the probe: Meta Knight's
                       // SpecialNSpin makes its hitboxes again only as the spin's animation wraps, past its
                       // Asynchronous Timer 180; Fox's Attack100 the same way; claim brawl.psa.loop-rest-goto)
            put(&t->out, SM_SCRIPT_HDR(SOP_WAIT_LOOP, 1));
            put(&t->out, 2);
            break;
        case 0x0003:   // Frame Clear: the script's clock restarts at 0 (acCmdInterpreter::systemCmdFuncFrameClr 0x8013B058, the system command
                       // table at 0x80409520: End, Wait, Frame, Frame Clear, Loop ...): a loop's "Frame 20" after it counts from here, not from the
                       // motion's frame (the probe: Wario's bite wrapped at rate 4 to frame 2 bites at frame 22; claim brawl.psa.frame-clear)
            put(&t->out, SM_SCRIPT_HDR(SOP_CLOCK_CLEAR, 0));
            break;
        case 0x0102:
            game(t, ms, pc, BRAWL_SOP_LOOP_REST, ev, args, argc, args_at);
            break;
        case 0x0018: {   // Break: out of the innermost Switch (to after its End Switch) or loop
            int i = depth - 1;
            while (i >= 0 && st[i].kind == 0) i--;
            if (i < 0) { d->unbalanced++; break; }
            put(&t->out, SM_SCRIPT_HDR(st[i].kind == 1 ? SOP_GOTO : SOP_LOOP_BREAK, 1));
            put(&t->out, 0);
            pend_add(st[i].kind == 1 ? &st[i].end : &st[i].skip, t->out.n - 1, d);
            break;
        }
        default:
            game(t, ms, pc, module == 0x00 ? BRAWL_SOP_OTHER : classify(module, code), ev, args, argc, args_at);
            break;
        }
        pc += 8;
        if (stop) return;
    }
    for (int i = depth - 1; i >= 0; i--) {
        pend_resolve(&t->out, &st[i].skip, t->out.n);
        pend_resolve(&t->out, &st[i].end, t->out.n);
    }
    put(&t->out, SM_SCRIPT_HDR(SOP_RETURN, 0));
}

const Script *brawl_script_translate(const BrawlScriptCtx *ctx, DataAddr entry, const char *name, BrawlScriptDiag *diag)
{
    BrawlScriptDiag scratch;
    if (!diag) { memset(&scratch, 0, sizeof scratch); diag = &scratch; }
    if (!entry) return NULL;
    Tx t = { 0 };
    t.ctx = ctx;
    t.d = diag;
    // The entry is translated first, so it starts at word 0; then everything it reaches.
    run(&t, entry, ctx->ms);
    while (t.ntodo) {
        Todo td = t.todo[--t.ntodo];
        if (map_find(&t.map, td.at) >= 0) continue;
        run(&t, td.at, td.ms);
    }
    free(t.todo);
    for (u32 i = 0; i < t.nfix; i++) {
        long w = map_find(&t.map, t.fix[i].target);
        t.out.w[t.fix[i].at] = w >= 0 ? (u32)w : BRAWL_NO_TARGET;
    }
    free(t.fix);
    free(t.map.src);
    free(t.map.dst);
    Script *s = calloc(1, sizeof *s);
    s->name = name;
    s->nwords = t.out.n;
    s->words = t.out.w;
    return s;
}

void brawl_script_free(const Script *s)
{
    if (!s) return;
    free((void *)s->words);
    free((void *)s);
}

// --- tunable arguments ---

// The tunable arguments of the event `fc` (module << 8 | code) by position.
u8 brawl_move_arg_kind(u32 fc, u32 i)
{
    switch (fc) {
    case 0x0600: case 0x0615: case 0x062B: case 0x062C:   // Offensive / Special Offensive / Thrown / Bump Collision (id+group+bone, damage,
        if (i == 1 || i == 2 || (i >= 5 && i <= 11)) return BRAWL_MA_PLAIN;   // angle, kbg|wkb, shield damage|bkb, size, offset xyz, trip, hitlag, sdi)
        if (i == 3 || i == 4) return BRAWL_MA_PACKED;
        return fc == 0x0615 && i == 13 ? BRAWL_MA_PLAIN : BRAWL_MA_NONE;            // (the rehit rate of 06 15)
    case 0x0601: case 0x0602: case 0x0614: return i == 1 ? BRAWL_MA_PLAIN : BRAWL_MA_NONE;   // Change / Add Hitbox Damage, Change Size (id, value)
    case 0x061B: return i >= 2 && i <= 4 ? BRAWL_MA_PLAIN : BRAWL_MA_NONE;                    // Move Hitbox (id, bone, offset xyz)
    case 0x060A: return i >= 2 && i <= 5 ? BRAWL_MA_PLAIN : BRAWL_MA_NONE;                    // Catch Collision (id, bone, size, offset xyz)
    case 0x060E: return i >= 2 && i <= 6 ? BRAWL_MA_PLAIN : BRAWL_MA_NONE;                    // Throw Specifier (id, bone, damage, angle, kbg, wkb, bkb)
    case 0x0E01: case 0x0E08: return i <= 1 ? BRAWL_MA_PLAIN : BRAWL_MA_NONE;                 // Add / Set Momentum (x, y)
    case 0x0400: return i == 2 ? BRAWL_MA_PLAIN : BRAWL_MA_NONE;                               // Change Subaction (sub, pass, rate)
    case 0x0406: case 0x0407: case 0x0414: return i == 0 ? BRAWL_MA_PLAIN : BRAWL_MA_NONE;    // Set Animation Frame, Frame Speed Modifier, Subactions 14
    case 0x100C: return i == 1 ? BRAWL_MA_PLAIN : BRAWL_MA_NONE;                               // Article Frame Speed (article, rate)
    case 0x1E00: return i == 1 ? BRAWL_MA_PLAIN : BRAWL_MA_NONE;                               // Armor (kind, tolerance)
    case 0x1E03: return i == 0 ? BRAWL_MA_PLAIN : BRAWL_MA_NONE;                               // Add/Subtract Damage
    case 0x1F0E: return i <= 1 ? BRAWL_MA_PLAIN : BRAWL_MA_NONE;                               // Throw Item (offset x, y)
    default: return BRAWL_MA_NONE;
    }
}

// --- dump ----------------------------------------------------------------------------------------

static const char *const kSop[BRAWL_SOP_COUNT] = {
    "COSMETIC", "OTHER", "IF", "AND", "OR", "SWITCH", "CASE", "DEFAULT", "END_SWITCH", "WAIT_VAR", "THREAD",
    "INTERRUPT", "IASA", "MOTION", "POSTURE", "HITBOX", "HITBOX_MOD", "GRAB", "HURTBOX", "COLLISION", "KINETIC",
    "GROUND", "SLOPE", "CONTROLLER", "FIGHTER", "DAMAGE", "ARTICLE", "VARIABLE", "ITEM", "LOOP_REST", "RAM_REF", "REST",
};

const char *brawl_sop_name(u32 op) { return op < BRAWL_SOP_COUNT ? kSop[op] : "?"; }

static f32 asf(u32 u) { f32 f; memcpy(&f, &u, 4); return f; }

void brawl_script_dump(FILE *out, const Script *s)
{
    static const char *const kCore[SOP_COUNT] = { "END", "WAIT_REL", "WAIT_ABS", "WAIT_LOOP", "LOOP_BEGIN", "LOOP_END",
                                                  "CALL", "RETURN", "GOTO", "SET_FLAG", "GAME", "YIELD",
                                                  "LOOP_BREAK", "EXEC_AT", "IF_EXEC", "IF_LOCAL", "SET_LOCAL", "CLOCK_CLEAR" };
    for (u32 pc = 0; pc < s->nwords;) {
        u32 h = s->words[pc], op = SM_SCRIPT_OP(h), n = SM_SCRIPT_NARGS(h);
        const u32 *a = &s->words[pc + 1];
        fprintf(out, "  %4u  ", pc);
        switch (op) {
        case SOP_WAIT_REL: case SOP_WAIT_ABS: fprintf(out, "%s %g", kCore[op], asf(a[0])); break;
        case SOP_LOOP_BEGIN: fprintf(out, "LOOP_BEGIN %u", a[0]); break;
        case SOP_CLOCK_CLEAR: fprintf(out, "CLOCK_CLEAR"); break;
        case SOP_CALL: case SOP_GOTO: case SOP_LOOP_BREAK: fprintf(out, "%s @%u", kCore[op], a[0]); break;
        case SOP_GAME: {
            u32 ev = a[1];
            fprintf(out, "%-10s %08X %-28s", brawl_sop_name(a[0]), ev, brawl_event_name(ev));
            if (a[2] != BRAWL_NO_TARGET && brawl_sop_has_src(a[0]))
                fprintf(out, " ev@%s0x%X", a[2] & BRAWL_SRC_COMMON ? "common:" : "", (a[2] & BRAWL_SRC_SLOT) << 3);
            else if (a[2] != BRAWL_NO_TARGET) fprintf(out, " ->@%u", a[2]);
            for (u32 i = 3; i + 1 < n; i += 2) {
                u32 ty = a[i], v = a[i + 1];
                switch (ty) {
                case 0: fprintf(out, " %d", (s32)v); break;
                case 1: fprintf(out, " %gf", (f32)(s32)v / 60000.0F); break;
                case 2: if (v == BRAWL_NO_TARGET) fprintf(out, " @?"); else fprintf(out, " @%u", v); break;
                case 3: fprintf(out, " %s", v ? "true" : "false"); break;
                case 5: fprintf(out, " %s%s%u", (v >> 28) == 0 ? "IC" : (v >> 28) == 1 ? "LA" : (v >> 28) == 2 ? "RA" : "?",
                                ((v >> 24) & 0xF) == 0 ? "-Basic" : ((v >> 24) & 0xF) == 1 ? "-Float" : "-Bit", v & 0xFFFFFF);
                    break;
                case 6: fprintf(out, " %sreq%X", (v >> 31) ? "!" : "", v & 0xFFFF); break;
                default: fprintf(out, " t%u:%08x", ty, v); break;
                }
            }
            break;
        }
        default: fprintf(out, "%s", op < SOP_COUNT ? kCore[op] : "?"); break;
        }
        fputc('\n', out);
        pc += 1 + n;
    }
}
