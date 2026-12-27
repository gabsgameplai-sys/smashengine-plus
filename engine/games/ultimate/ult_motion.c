// ult_motion.c — see ult_motion.h.
#include "ult_motion.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static u16 le16(const u8 *p) { return (u16)(p[0] | p[1] << 8); }
static u32 le32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static u64 le64(const u8 *p) { return (u64)le32(p) | (u64)le32(p + 4) << 32; }

bool ult_motion_list_parse(const u8 *d, u32 size, UltMotionList *out, char *err, size_t errlen)
{
    char scratch[128];
    if (!err) err = scratch, errlen = sizeof scratch;
    memset(out, 0, sizeof *out);
    if (size < 24 || le64(d) != ult_hash40("motion")) { snprintf(err, errlen, "not a motion_list"); return false; }
    out->folder = le64(d + 8);
    u64 n = le64(d + 16);
    if (n > 100000) { snprintf(err, errlen, "bad motion count"); return false; }
    out->m = calloc(n ? n : 1, sizeof *out->m);
    u32 p = 24;
    for (u64 i = 0; i < n; i++) {
        UltMotion *m = &out->m[out->n];
        if (p + 32 > size) goto trunc;
        m->kind = le64(d + p);
        m->game_script = le64(d + p + 8);
        m->flags = le16(d + p + 16);
        m->blend_frames = d[p + 18];
        m->nanims = d[p + 19];
        u32 sz = le32(d + p + 20);
        p += 24;
        if (m->nanims > ULT_MAX_ANIMS) { snprintf(err, errlen, "motion %llu: %u animations", (unsigned long long)i, m->nanims); goto bad; }
        if (p + 9u * m->nanims > size) goto trunc;
        for (u32 k = 0; k < m->nanims; k++) m->anim[k] = le64(d + p + 8 * k);
        p += 8u * m->nanims;
        for (u32 k = 0; k < m->nanims; k++) m->anim_unk[k] = d[p + k];
        p += m->nanims;
        p = (p + 3) & ~3u;
        u32 ns = sz / 8;
        if (ns > ULT_MAX_SCRIPTS || p + sz > size) { if (ns > ULT_MAX_SCRIPTS) { snprintf(err, errlen, "motion %llu: %u scripts", (unsigned long long)i, ns); goto bad; } goto trunc; }
        m->nscripts = (u8)ns;
        for (u32 k = 0; k < ns; k++) m->script[k] = le64(d + p + 8 * k);
        p += 8 * ns;
        if (sz % 8 == 4) {
            m->have_extra = true;
            m->xlu_start = d[p], m->xlu_end = d[p + 1], m->cancel_frame = d[p + 2], m->no_stop_intp = d[p + 3] != 0;
            p += 4;
        }
        out->n++;
    }
    return true;
trunc:
    snprintf(err, errlen, "truncated at motion %u", out->n);
bad:
    ult_motion_list_free(out);
    return false;
}

void ult_motion_list_free(UltMotionList *ml)
{
    free(ml->m);
    memset(ml, 0, sizeof *ml);
}

