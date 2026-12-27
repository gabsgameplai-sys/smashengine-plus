// sm_importreport.c — see sm_importreport.h.
#include "sm_importreport.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static _Thread_local ImportRecord *t_rec;

ImportRecord *importreport_current(void) { return t_rec; }

static void text_init(ImportText *t, size_t limit)
{
    memset(t, 0, sizeof *t);
    t->limit = limit;
}

static void text_add(ImportText *t, const char *s, size_t n)
{
    if (t->cut) return;
    if (t->n + n + 1 > t->limit) {
        static const char kCut[] = "(... more, cut here: the record's limit)\n";
        s = kCut;
        n = sizeof kCut - 1;
        t->cut = true;
    }
    if (t->n + n + 1 > t->cap) {
        size_t c = t->cap ? t->cap : 1024;
        while (c < t->n + n + 1) c *= 2;
        char *b = realloc(t->s, c);
        if (!b) return;
        t->s = b, t->cap = c;
    }
    memcpy(t->s + t->n, s, n);
    t->n += n;
    t->s[t->n] = 0;
}

static void text_vline(ImportText *t, const char *fmt, va_list ap)
{
    char b[1024];
    int k = vsnprintf(b, sizeof b - 1, fmt, ap);
    if (k < 0) return;
    size_t n = (size_t)k < sizeof b - 1 ? (size_t)k : sizeof b - 2;
    if (!n || b[n - 1] != '\n') b[n++] = '\n';
    text_add(t, b, n);
}

ImportRecord *importreport_begin(const char *source)
{
    if (t_rec) {
        t_rec->depth++;
        return t_rec;
    }
    ImportRecord *r = calloc(1, sizeof *r);
    if (!r) return NULL;
    snprintf(r->source, sizeof r->source, "%s", source ? source : "");
    text_init(&r->seen, 32u << 10);
    text_init(&r->bytes, 8u << 10);
    text_init(&r->steps, 8u << 10);
    r->mark = -1;
    r->start_s = (f64)time(NULL);
    t_rec = r;
    return r;
}

void importreport_note(const char *fmt, ...)
{
    ImportRecord *r = t_rec;
    if (!r) return;
    r->seq++;
    va_list ap;
    va_start(ap, fmt);
    text_vline(&r->seen, fmt, ap);
    va_end(ap);
}

void importreport_step(const char *fmt, ...)
{
    ImportRecord *r = t_rec;
    if (!r) return;
    r->seq++;
    va_list ap;
    va_start(ap, fmt);
    text_vline(&r->steps, fmt, ap);
    va_end(ap);
}

bool importreport_check(bool ok, const char *what, const char *expected, const char *found_fmt, ...)
{
    ImportRecord *r = t_rec;
    if (!r) return ok;
    if (r->nchecks >= IMPORTREPORT_MAX_CHECKS) return ok;
    if (!r->checks) r->checks = calloc(IMPORTREPORT_MAX_CHECKS, sizeof *r->checks);
    if (!r->checks) return ok;
    ImportCheck *c = &r->checks[r->nchecks++];
    c->ok = ok;
    c->seq = ++r->seq;
    snprintf(c->what, sizeof c->what, "%s", what ? what : "");
    snprintf(c->expected, sizeof c->expected, "%s", expected ? expected : "");
    if (found_fmt) {
        va_list ap;
        va_start(ap, found_fmt);
        vsnprintf(c->found, sizeof c->found, found_fmt, ap);
        va_end(ap);
    }
    return ok;
}

void importreport_bytes(const char *what, u64 offset, const void *b, size_t n)
{
    ImportRecord *r = t_rec;
    if (!r || !b || !n || r->ndumps >= IMPORTREPORT_MAX_DUMPS) return;
    r->ndumps++;
    if (n > IMPORTREPORT_MAX_BYTES) n = IMPORTREPORT_MAX_BYTES;
    char line[160];
    int k = snprintf(line, sizeof line, "%s: %u bytes at 0x%llx\n", what ? what : "bytes", (unsigned)n, (unsigned long long)offset);
    text_add(&r->bytes, line, (size_t)k);
    const u8 *p = b;
    for (size_t o = 0; o < n; o += 16) {
        size_t m = n - o < 16 ? n - o : 16, w = (size_t)snprintf(line, sizeof line, "  %04llx ", (unsigned long long)(offset + o));
        for (size_t i = 0; i < 16; i++) w += (size_t)(i < m ? snprintf(line + w, sizeof line - w, " %02x", p[o + i]) : snprintf(line + w, sizeof line - w, "   "));
        w += (size_t)snprintf(line + w, sizeof line - w, "  ");
        for (size_t i = 0; i < m; i++) {   // (letters, digits and a few marks only: no path separators in a report)
            u8 c = p[o + i];
            bool plain = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == ' ' || c == '_' || c == '-';
            line[w++] = plain ? (char)c : '.';
        }
        line[w++] = '\n';
        text_add(&r->bytes, line, w);
    }
}

ImportRecord *importreport_end(void)
{
    ImportRecord *r = t_rec;
    if (!r) return NULL;
    if (r->depth > 0) {
        r->depth--;
        return NULL;
    }
    t_rec = NULL;
    return r;
}

void importreport_free(ImportRecord *r)
{
    if (!r) return;
    free(r->seen.s);
    free(r->bytes.s);
    free(r->steps.s);
    free(r->checks);
    free(r);
}

const ImportCheck *importreport_first_failed(const ImportRecord *r)
{
    for (u32 i = 0; r && i < r->nchecks; i++)
        if (!r->checks[i].ok) return &r->checks[i];
    return NULL;
}
