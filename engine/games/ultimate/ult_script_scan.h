// ult_script_scan.h — reading a compiled ACMD game script (sm_script.h words, ult_acmd.c's encoding) for the calls the presentation needs without
// running it: the article partial motions a fighter's script asks (ArticleModule::add_motion_partial: the Aegis's blade, claim ult.eflame.esword-open)
// and the optional hit effect it gives a box (AttackModule::set_optional_hit_effect, claim ult.vfx.optional-hit-effect). Header-only so a test can walk
// synthetic words (engine/games/ultimate/tests/script_scan.c). Presentation only: nothing runs, no sim state is read or written.
#ifndef ULT_SCRIPT_SCAN_H
#define ULT_SCRIPT_SCAN_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "sm_script.h"
#include "ult_acmd.h"

static inline float ult_scan_f32(uint32_t v)
{
    float f;
    memcpy(&f, &v, 4);
    return f;
}

// A SOP_GAME op's argument k (0 = self): its tag (ULT_ARG_*) and value (40 bits for a hash). `a` is the op's words after the op id: a[0] the op class,
// a[1] the call name's CRC-32, a[2] / a[3] the op's own, then (tag << 24 | high byte, low word) pairs from a[4].
static inline uint32_t ult_scan_tag(const uint32_t *a, uint32_t na, uint32_t k) { return 4 + 2 * k < na ? a[4 + 2 * k] >> 24 : ULT_ARG_NONE; }
static inline uint64_t ult_scan_val(const uint32_t *a, uint32_t na, uint32_t k)
{
    return 5 + 2 * k < na ? ((uint64_t)(a[4 + 2 * k] & 0xFF) << 32) | a[5 + 2 * k] : 0;
}

// Walk the script's calls up to script frame `frame`: `visit` gets each SOP_GAME op (its words after the op id) and the frame it runs at. callscript
// sub-scripts (SOP_CALL) are walked in place; a negated is_excute guard is skipped (as ult_vfx.c's scan does); the walk stops at a wait past `frame`.
typedef void (*UltScanVisit)(void *user, const uint32_t *a, uint32_t na, float t);
static inline void ult_script_scan(const uint32_t *words, uint32_t nwords, float frame, UltScanVisit visit, void *user)
{
    uint32_t pc = 0, steps = 0, ret[SM_SCRIPT_STACK], sp = 0;
    float t = 0.0F;
    while (pc < nwords && steps++ < 4000) {
        const uint32_t w0 = words[pc], op = SM_SCRIPT_OP(w0), na = SM_SCRIPT_NARGS(w0);
        const uint32_t *a = &words[pc + 1];
        uint32_t next = pc + 1 + na;
        if (next > nwords) return;
        switch (op) {
        case SOP_END: return;
        case SOP_WAIT_ABS: t = na ? ult_scan_f32(a[0]) : t; break;
        case SOP_WAIT_REL: t += na ? ult_scan_f32(a[0]) : 0.0F; break;
        case SOP_WAIT_LOOP: return;
        case SOP_CALL: if (sp < SM_SCRIPT_STACK && na) ret[sp++] = next, next = a[0]; break;
        case SOP_RETURN: if (!sp) return; next = ret[--sp]; break;
        case SOP_GOTO: if (na) next = a[0]; break;
        case SOP_IF_EXEC: if (na > 1 && (a[1] & 1)) next = a[0]; break;
        case SOP_GAME: if (t <= frame + 0.0001F) visit(user, a, na, t); break;
        default: break;
        }
        if (t > frame + 0.0001F) return;
        pc = next;
    }
}

// ArticleModule::add_motion_partial(article, part set, motion, rate, ...): the last call by `frame` (crc: the name's CRC-32).
typedef struct UltScanPartial { uint32_t crc; uint64_t kind; float rate, at; bool found; } UltScanPartial;
static inline void ult_scan_visit_partial(void *user, const uint32_t *a, uint32_t na, float t)
{
    UltScanPartial *p = (UltScanPartial *)user;
    if (a[1] != p->crc || ult_scan_tag(a, na, 3) != ULT_ARG_HASH40) return;   // (self, the article, the part set, the motion, the rate)
    p->kind = ult_scan_val(a, na, 3);
    p->rate = ult_scan_tag(a, na, 4) == ULT_ARG_FLOAT ? ult_scan_f32((uint32_t)ult_scan_val(a, na, 4)) : 1.0F;
    p->at = t, p->found = true;
}
static inline bool ult_scan_partial(const uint32_t *words, uint32_t nwords, float frame, uint32_t crc, uint64_t *kind, float *rate, float *at)
{
    UltScanPartial p = { crc, 0, 1.0F, 0.0F, false };
    ult_script_scan(words, nwords, frame, ult_scan_visit_partial, &p);
    if (!p.found) return false;
    *kind = p.kind, *rate = p.rate, *at = p.at;
    return true;
}

// AttackModule::set_optional_hit_effect(id, effect): the effect box `id` has by `frame`, cleared by a later ATTACK of the same id (crc_set / crc_attack:
// the CRC-32 of "AttackModule::set_optional_hit_effect" / "macros::ATTACK"). 0 none.
typedef struct UltScanOpt { uint32_t crc_set, crc_attack; int64_t id; uint64_t eff; } UltScanOpt;
static inline void ult_scan_visit_opt(void *user, const uint32_t *a, uint32_t na, float t)
{
    (void)t;
    UltScanOpt *o = (UltScanOpt *)user;
    const int64_t id = ult_scan_tag(a, na, 1) == ULT_ARG_INT ? (int64_t)(int32_t)(uint32_t)ult_scan_val(a, na, 1) : -1;
    if (a[1] == o->crc_attack && id == o->id) o->eff = 0;
    else if (a[1] == o->crc_set && id == o->id && ult_scan_tag(a, na, 2) == ULT_ARG_HASH40) o->eff = ult_scan_val(a, na, 2);
}
static inline uint64_t ult_scan_optional_hit(const uint32_t *words, uint32_t nwords, float frame, uint32_t crc_set, uint32_t crc_attack, int32_t id)
{
    UltScanOpt o = { crc_set, crc_attack, id, 0 };
    ult_script_scan(words, nwords, frame, ult_scan_visit_opt, &o);
    return o.eff;
}

// ArticleModule::generate_article / generate_article_enable (id, linked) and remove_exist / remove (id) by `frame`: the owner's script articles that stand
// then (PB-U-MODELS, claim ult.model.script-articles). The id is the call's first argument after the module accessor (a CONST: the lua constant's value,
// FIGHTER_<OWNER>_GENERATE_ARTICLE_<NAME>), linked its second (generate_article(id, true): the article rides the owner's model). A remove clears the id;
// a second generate keeps the first's frame. At most `max` ids are kept (the first generated).
typedef struct UltScanArt { uint32_t crc_gen, crc_gen2, crc_rm, crc_rm2; int32_t id[8]; uint8_t linked[8]; float at[8]; uint32_t n, max; } UltScanArt;
static inline void ult_scan_visit_art(void *user, const uint32_t *a, uint32_t na, float t)
{
    UltScanArt *s = (UltScanArt *)user;
    const bool gen = a[1] == s->crc_gen || a[1] == s->crc_gen2, rm = a[1] == s->crc_rm || a[1] == s->crc_rm2;
    if (!gen && !rm) return;
    const uint32_t k = ult_scan_tag(a, na, 0) == ULT_ARG_SELF ? 1 : 0;   // (the id's argument: after the module accessor when the call names it)
    const uint32_t tag = ult_scan_tag(a, na, k);
    if (tag != ULT_ARG_CONST && tag != ULT_ARG_INT) return;
    const int32_t id = (int32_t)(uint32_t)ult_scan_val(a, na, k);
    uint32_t i = 0;
    while (i < s->n && s->id[i] != id) i++;
    if (rm) {
        if (i < s->n) {   // (closed up)
            for (uint32_t j = i + 1; j < s->n; j++) s->id[j - 1] = s->id[j], s->linked[j - 1] = s->linked[j], s->at[j - 1] = s->at[j];
            s->n--;
        }
        return;
    }
    if (i < s->n || s->n >= s->max || s->n >= 8) return;
    s->id[s->n] = id, s->linked[s->n] = ult_scan_tag(a, na, k + 1) == ULT_ARG_BOOL && (ult_scan_val(a, na, k + 1) & 1) ? 1 : 0, s->at[s->n] = t, s->n++;
}
// ArticleModule::change_motion(id, motion, ...) by `frame` (crc: the CRC-32 of "ArticleModule::change_motion"): the last motion the script set for article
// `id` and the frame it was asked at (false: none; claim ult.model.script-article-motion, Palutena's wings in her smash attacks).
typedef struct UltScanArtMot { uint32_t crc; int32_t id; uint64_t kind; float at; bool found; } UltScanArtMot;
static inline void ult_scan_visit_artmot(void *user, const uint32_t *a, uint32_t na, float t)
{
    UltScanArtMot *m = (UltScanArtMot *)user;
    if (a[1] != m->crc) return;
    const uint32_t k = ult_scan_tag(a, na, 0) == ULT_ARG_SELF ? 1 : 0;
    const uint32_t tag = ult_scan_tag(a, na, k);
    if ((tag != ULT_ARG_CONST && tag != ULT_ARG_INT) || (int32_t)(uint32_t)ult_scan_val(a, na, k) != m->id || ult_scan_tag(a, na, k + 1) != ULT_ARG_HASH40) return;
    // (a smash attack's resume, `change_motion(id, same motion, true, get_float(SMASH_RESTART_FRAME))` at the hold frame: the article goes on from that frame,
    //  not from 0; Kazooie in Banjo's forward smash ran 9 frames behind his body, sp_buddy_nrm_fsmash 449-470. Claim ult.model.article-motion-restart.
    //  Inkling's, Byleth's and Isabelle's smash articles use the same call)
    if (m->found && m->kind == ult_scan_val(a, na, k + 1) && ult_scan_tag(a, na, k + 3) != ULT_ARG_FLOAT) return;
    m->kind = ult_scan_val(a, na, k + 1), m->at = t, m->found = true;
}
static inline bool ult_scan_article_motion(const uint32_t *words, uint32_t nwords, float frame, uint32_t crc, int32_t id, uint64_t *kind, float *at)
{
    UltScanArtMot m = { crc, id, 0, 0.0F, false };
    ult_script_scan(words, nwords, frame, ult_scan_visit_artmot, &m);
    if (!m.found) return false;
    *kind = m.kind, *at = m.at;
    return true;
}

static inline uint32_t ult_scan_articles(const uint32_t *words, uint32_t nwords, float frame, const uint32_t crc[4], UltScanArt *out, uint32_t max)
{
    memset(out, 0, sizeof *out);
    out->crc_gen = crc[0], out->crc_gen2 = crc[1], out->crc_rm = crc[2], out->crc_rm2 = crc[3], out->max = max;
    ult_script_scan(words, nwords, frame, ult_scan_visit_art, out);
    return out->n;
}

#endif
