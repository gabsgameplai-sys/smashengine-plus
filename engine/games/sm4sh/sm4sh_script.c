// sm4sh_script.c — Smash 4 ACMD -> the core script VM (see sm4sh_script.h).
#include "sm4sh_script.h"

#include <stdlib.h>
#include <string.h>

#include "gen/sm4sh_acmd.h"
#include "sm_be.h"

enum {
    OP_FRAME = 0x42ACFE7Du, OP_WAIT = 0x4B7B6E51u, OP_SET_LOOP = 0x0EB375E3u, OP_GOTO = 0x38A3EC78u,
    OP_CALL = 0xFA1BC28Au, OP_JUMP = 0x9126EBA2u, OP_LOOP_REST = 0xCD25726Bu, OP_END = 0x5766F889u,
    OP_ELSE = 0x895B9275u, OP_TRUE = 0xA5BD4F32u, OP_FALSE = 0x870CF021u, OP_IS_BOOL = 0x47810508u,
    OP_IS_NOT_BOOL = 0xC31DF569u,
};

static const Sm4shAcmdInfo *info(u32 op)
{
    int lo = 0, hi = SM4SH_NACMD - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (kSm4shAcmd[mid].crc == op) return &kSm4shAcmd[mid];
        if (kSm4shAcmd[mid].crc < op) lo = mid + 1;
        else hi = mid - 1;
    }
    return NULL;
}

const char *sm4sh_acmd_name(u32 op)
{
    const Sm4shAcmdInfo *i = info(op);
    return i ? i->name : "?";
}

const char *sm4sh_sop_name(u32 op)
{
    static const char *const k[SM4SH_SOP_COUNT] = { "COSMETIC", "OTHER", "IF", "COND_MARKER", "LOOP_REST", "TEST",
                                                   "MOTION", "HITBOX", "HITBOX_MOD", "GRAB", "HURTBOX", "DAMAGE",
                                                   "TRANSITION", "VARIABLE", "KINETIC", "GROUND", "FIGHTER",
                                                   "ARTICLE", "ITEM", "FLOW" };
    return op < SM4SH_SOP_COUNT ? k[op] : "?";
}

bool sm4sh_acmd_open(const u8 *d, u32 size, Sm4shAcmdFile *f)
{
    memset(f, 0, sizeof *f);
    if (size < 0x10 || memcmp(d, "ACMD", 4)) return false;
    f->little = d[4] == 2;
    if (f->little) return false;   // 3DS data: not handled
    f->d = d;
    f->size = size;
    f->nscripts = be_u32(d + 8);
    f->ncommands = be_u32(d + 12);
    f->table = d + 0x10;
    if (0x10 + 8ull * f->nscripts > size) return false;
    return true;
}

u32 sm4sh_acmd_hash_at(const Sm4shAcmdFile *f, u32 i) { return be_u32(f->table + 8 * i); }

u32 sm4sh_acmd_find(const Sm4shAcmdFile *f, u32 hash)
{
    for (u32 i = 0; i < f->nscripts; i++)
        if (be_u32(f->table + 8 * i) == hash) {
            u32 off = be_u32(f->table + 8 * i + 4);
            return off < f->size ? off : 0;
        }
    return 0;
}

// --- translation ----------------------------------------------------------------------------

typedef struct Buf { u32 *w; u32 n, cap; } Buf;

static void put(Buf *b, u32 v)
{
    if (b->n == b->cap) b->w = realloc(b->w, sizeof *b->w * (b->cap = b->cap ? b->cap * 2 : 128));
    b->w[b->n++] = v;
}

static u32 fbits(f32 f) { u32 u; memcpy(&u, &f, 4); return u; }

// Source positions are (file << 31 | byte offset): file 0 the fighter's, 1 the common one.
#define SRC(file, off) ((u32)(file) << 31 | (off))
#define SRC_FILE(s) ((s) >> 31)
#define SRC_OFF(s) ((s) & 0x7FFFFFFFu)

typedef struct Fix { u32 at, src; } Fix;   // IR word `at` <- IR index of source position src

typedef struct Tx {
    const Sm4shAcmdFile *f[2];
    Sm4shScriptDiag *d;
    Buf out;
    u32 *map[2];         // per file: source word index -> IR index (0xFFFFFFFF = none)
    Fix *fix;
    u32 nfix, capfix;
    u32 todo[256];       // script entry positions to translate
    int ntodo;
} Tx;

static void fix_add(Tx *t, u32 at, u32 src)
{
    if (t->nfix == t->capfix) t->fix = realloc(t->fix, sizeof *t->fix * (t->capfix = t->capfix ? t->capfix * 2 : 64));
    t->fix[t->nfix++] = (Fix){ at, src };
}

static void want(Tx *t, u32 entry)
{
    for (int i = 0; i < t->ntodo; i++)
        if (t->todo[i] == entry) return;
    if (t->ntodo < SM_ARRAY_COUNT(t->todo)) t->todo[t->ntodo++] = entry;
}

static void emit_game(Tx *t, u32 cls, u32 op, u32 target_src, const u8 *params, u32 nparams)
{
    put(&t->out, SM_SCRIPT_HDR(SOP_GAME, 3 + nparams));
    put(&t->out, cls);
    put(&t->out, op);
    if (target_src != SM4SH_NO_TARGET) fix_add(t, t->out.n, target_src);
    put(&t->out, SM4SH_NO_TARGET);
    for (u32 i = 0; i < nparams; i++) put(&t->out, be_u32(params + 4 * i));
    if (cls < SM4SH_SOP_COUNT) t->d->op_count[cls]++;
}

static void translate_one(Tx *t, u32 at)
{
    u32 fi = SRC_FILE(at), entry = SRC_OFF(at);
    const Sm4shAcmdFile *f = t->f[fi];
    u32 *map = t->map[fi];
    u32 loops[16];
    int nloops = 0;
    for (u32 p = entry;;) {
        if (p + 4 > f->size) { t->d->truncated++; put(&t->out, SM_SCRIPT_HDR(SOP_END, 0)); return; }
        if (map[p / 4] != 0xFFFFFFFFu) {   // ran into already translated code: continue there
            put(&t->out, SM_SCRIPT_HDR(SOP_GOTO, 1));
            put(&t->out, map[p / 4]);
            return;
        }
        u32 op = be_u32(f->d + p);
        const Sm4shAcmdInfo *in = info(op);
        if (!in || p + 4u * in->words > f->size) {
            if (!in) { t->d->unknown++; if (!t->d->first_unknown) t->d->first_unknown = op; }
            else t->d->truncated++;
            map[p / 4] = t->out.n;
            put(&t->out, SM_SCRIPT_HDR(SOP_END, 0));
            return;
        }
        t->d->commands++;
        map[p / 4] = t->out.n;
        const u8 *a = f->d + p + 4;
        u32 np = in->words - 1u, next = p + 4u * in->words;
        s32 off = np ? be_s32(a) : 0;
        switch (op) {
        case OP_FRAME:
            put(&t->out, SM_SCRIPT_HDR(SOP_WAIT_ABS, 1));
            put(&t->out, fbits(be_f32(a) - 1.0F));
            break;
        case OP_WAIT:
            put(&t->out, SM_SCRIPT_HDR(SOP_WAIT_REL, 1));
            put(&t->out, fbits(be_f32(a)));
            break;
        case OP_LOOP_REST:
            // Loop_Rest waits for the motion's reported wrap (argument 2), not for a frame below one step: a script started with its
            // motion (frame 0) took its first Loop_Rest as a wrap at once and ran its loop body twice on the motion's first tick (Toon Link's
            // bow loop SpecialN: frame(0) PLAY_SE(Special_N02) wait(1) Loop_Rest, two N02 at 359 where the game plays one,
            // snd_toonlink_bow_hold; claim sm4sh.acmd.loop-rest-once)
            put(&t->out, SM_SCRIPT_HDR(SOP_WAIT_LOOP, 1));
            put(&t->out, 2);
            break;
        case OP_SET_LOOP:
            put(&t->out, SM_SCRIPT_HDR(SOP_LOOP_BEGIN, 1));
            put(&t->out, off < 0 ? 0u : (u32)off);
            if (nloops < SM_ARRAY_COUNT(loops)) loops[nloops++] = next;
            break;
        case OP_GOTO: {
            u32 tgt = p + 4u * (u32)off;
            if (nloops && tgt == loops[nloops - 1]) {
                put(&t->out, SM_SCRIPT_HDR(SOP_LOOP_END, 0));
                nloops--;
            } else {
                t->d->goto_plain++;
                put(&t->out, SM_SCRIPT_HDR(SOP_GOTO, 1));
                fix_add(t, t->out.n, SRC(fi, tgt));
                put(&t->out, SM4SH_NO_TARGET);
            }
            break;
        }
        case OP_ELSE:
            put(&t->out, SM_SCRIPT_HDR(SOP_GOTO, 1));
            fix_add(t, t->out.n, SRC(fi, p + 4u * (u32)off));
            put(&t->out, SM4SH_NO_TARGET);
            break;
        case OP_TRUE: case OP_FALSE: case OP_IS_BOOL: case OP_IS_NOT_BOOL:
            emit_game(t, SM4SH_SOP_IF, op, SRC(fi, p + 4u * (u32)off), a + 4, np - 1);
            break;
        case OP_CALL: case OP_JUMP: {
            // Same file first (the fighter's own scripts), then the common file of the category.
            u32 h = be_u32(a), e = sm4sh_acmd_find(f, h), ef = fi;
            if (!e && t->f[1] && (e = sm4sh_acmd_find(t->f[1], h)) != 0) ef = 1, t->d->common_calls++;
            if (op == OP_CALL) t->d->calls++;
            else t->d->jumps++;
            if (!e) {
                t->d->calls_unresolved++;
                emit_game(t, SM4SH_SOP_OTHER, op, SM4SH_NO_TARGET, a, np);
                break;
            }
            want(t, SRC(ef, e));
            put(&t->out, SM_SCRIPT_HDR(op == OP_CALL ? SOP_CALL : SOP_GOTO, 1));
            fix_add(t, t->out.n, SRC(ef, e));
            put(&t->out, SM4SH_NO_TARGET);
            // A JUMP doesn't return, but the commands after it can still be branch targets
            // (Shulk: "True(4) JUMP(x) <else code>"): keep translating to Script_End.
            break;
        }
        case OP_END:
            put(&t->out, SM_SCRIPT_HDR(SOP_RETURN, 0));
            return;
        default:
            emit_game(t, in->cls == SM4SH_SOP_FLOW ? SM4SH_SOP_OTHER : in->cls, op, SM4SH_NO_TARGET, a, np);
            // A hitbox or throw command carries where it came from in its (otherwise unused) branch-target word: the file (0 the
            // fighter's own, 1 the common one) and the byte offset of the command. Lab mode names its arguments by it (sm4sh_tune.c).
            if (in->cls == SM4SH_SOP_HITBOX || in->cls == SM4SH_SOP_GRAB) t->out.w[t->out.n - np - 1u] = SRC(fi, p);
            // WAIT_LOOP_CLR waits for the motion's wrap as Loop_Rest does (the command stays for the effects' reader, sm4sh_vfx.c): Kirby's rapid
            // jab (Attack100, 20 frames) makes its boxes again at frame 0 of the next pass, not at frame 18 as its last pass ends (the sweep's kirby
            // jab 464: no box in the game; claim sm4sh.acmd.wait-loop-clr)
            // (it rests until the motion's reported wrap (argument 2), so a script a frame behind its motion takes the wrap on the wrap's own tick:
            // Fox's rapid jab raises its point after the wrap before the status's main reads it, jab_fox_rapid's systrace 428)
            // (WAIT_LOOP, 0x5F4CF775, the same: Wario's Chomp chews once a pass of SpecialNBite, at its frame 20, wario sp_n 434, 478, 523;
            // a no-op made its box again on the next frame and chewed every few)
            if (in->cls == SM4SH_SOP_LOOP_REST || op == 0x5F4CF775u) {
                put(&t->out, SM_SCRIPT_HDR(SOP_WAIT_LOOP, 1));
                put(&t->out, 2);
            }
            break;
        }
        p = next;
    }
}

const Script *sm4sh_script_translate(const Sm4shAcmdFile *f, const Sm4shAcmdFile *common, u32 hash, const char *name,
                                     Sm4shScriptDiag *diag)
{
    Sm4shScriptDiag scratch;
    if (!diag) diag = &scratch;
    memset(diag, 0, sizeof *diag);
    u32 entry = sm4sh_acmd_find(f, hash);
    if (!entry) return NULL;
    Tx t = { .f = { f, common }, .d = diag };
    for (int k = 0; k < 2; k++) {
        if (!t.f[k]) continue;
        t.map[k] = malloc(sizeof *t.map[k] * (t.f[k]->size / 4 + 1));
        memset(t.map[k], 0xFF, sizeof *t.map[k] * (t.f[k]->size / 4 + 1));
    }
    want(&t, SRC(0, entry));
    for (int i = 0; i < t.ntodo; i++)
        if (t.map[SRC_FILE(t.todo[i])][SRC_OFF(t.todo[i]) / 4] == 0xFFFFFFFFu) translate_one(&t, t.todo[i]);
    for (u32 i = 0; i < t.nfix; i++) {
        u32 src = t.fix[i].src, fi = SRC_FILE(src), off = SRC_OFF(src);
        u32 ir = t.f[fi] && off < t.f[fi]->size ? t.map[fi][off / 4] : 0xFFFFFFFFu;
        if (ir == 0xFFFFFFFFu) diag->bad_targets++;
        t.out.w[t.fix[i].at] = ir == 0xFFFFFFFFu ? SM4SH_NO_TARGET : ir;
    }
    // A SOP_GOTO/SOP_CALL with no target would jump to garbage: turn it into the end of the thread.
    for (u32 pc = 0; pc < t.out.n;) {
        u32 h = t.out.w[pc], o = SM_SCRIPT_OP(h), n = SM_SCRIPT_NARGS(h);
        if ((o == SOP_GOTO || o == SOP_CALL) && t.out.w[pc + 1] == SM4SH_NO_TARGET) t.out.w[pc] = SM_SCRIPT_HDR(SOP_END, n);
        pc += 1 + n;
    }
    free(t.map[0]);
    free(t.map[1]);
    free(t.fix);
    Script *s = calloc(1, sizeof *s);
    s->name = name;
    s->nwords = t.out.n;
    s->words = t.out.w;
    return s;
}

void sm4sh_script_free(const Script *s)
{
    if (!s) return;
    free((void *)s->words);
    free((void *)s);
}

void sm4sh_script_dump(FILE *o, const Script *s)
{
    static const char *const core[SOP_COUNT] = { "END", "WAIT_REL", "WAIT_ABS", "WAIT_LOOP", "LOOP_BEGIN",
                                                 "LOOP_END", "CALL", "RETURN", "GOTO", "SET_FLAG", "GAME" };
    for (u32 pc = 0; pc < s->nwords;) {
        u32 h = s->words[pc], op = SM_SCRIPT_OP(h), n = SM_SCRIPT_NARGS(h);
        fprintf(o, "  %4u  %-10s", pc, op < SOP_COUNT ? core[op] : "?");
        const u32 *a = &s->words[pc + 1];
        if (op == SOP_WAIT_REL || op == SOP_WAIT_ABS) {
            f32 v;
            memcpy(&v, a, 4);
            fprintf(o, " %g", v);
        } else if (op == SOP_GAME && n >= 3) {
            const Sm4shAcmdInfo *in = info(a[1]);
            fprintf(o, " %-11s %s(", sm4sh_sop_name(a[0]), in ? in->name : "?");
            for (u32 i = 3; i < n; i++) {
                char t = in && i - 3 < strlen(in->fmt) ? in->fmt[i - 3] : '0';
                if (t == '1') { f32 v; memcpy(&v, &a[i], 4); fprintf(o, "%s%g", i > 3 ? ", " : "", v); }
                else if (t == '3') fprintf(o, "%svar:%08X", i > 3 ? ", " : "", a[i]);
                else fprintf(o, "%s%d", i > 3 ? ", " : "", (s32)a[i]);
            }
            fputc(')', o);
            if (a[0] == SM4SH_SOP_IF && a[2] != SM4SH_NO_TARGET) fprintf(o, " -> %u", a[2]);
        } else {
            for (u32 i = 0; i < n; i++) fprintf(o, " %u", a[i]);
        }
        fputc('\n', o);
        pc += 1 + n;
    }
}
