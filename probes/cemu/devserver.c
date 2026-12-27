// devserver.c: interactive research server for the Cemu probe (enabled with the probe arg
// "dev=<port>", or run_probe.py --dev <port>). It is how the addresses in ADDRESSES.md were
// found. dev.py talks to it over TCP, one text command per line, one reply per command:
//
//   r <addr> <len>              -> hex bytes
//   w <addr> <hex>              -> ok
//   dump <addr> <len> <path>    -> ok (raw big-endian bytes to a host file)
//   pad <hold> <lx> <ly> <rx> <ry>   VPAD override (hold = VPAD button mask, hex; sticks -1..1)
//   padoff                      -> stop overriding VPAD
//   hook <addr> [max]           -> log register state on each hit (default 64 hits)
//   unhook <addr>
//   hits                        -> drained hit log, one line per hit
//   freeze / thaw               -> park / release the emulation thread at the next VPAD read
//   step <n>                    -> run n VPAD reads, then freeze again
//   frames                      -> number of VPAD reads so far
//   syms <path>                 -> write "addr lib name" for every symbol Cemu knows
//   quit
//
// Reads while thawed race the game; freeze first when a consistent snapshot matters.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "devserver.h"

#define MAX_DEV_HOOKS 64
#define MAX_HITS 4096

typedef struct { uint32_t addr; int left; } dev_hook;
typedef struct { uint32_t pc, lr, ctr, thread, gpr[32]; double fpr[8]; uint32_t bt[12]; } dev_hit;

static const cemu_probe_host *H;
static pthread_mutex_t s_mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_cond = PTHREAD_COND_INITIALIZER;
static dev_hook s_hooks[MAX_DEV_HOOKS];
static dev_hit s_hits[MAX_HITS];
static int s_nhits;
static volatile long s_frames;
static int s_frozen, s_parked;
static long s_step_left = -1;
static int s_pad_on;
static uint32_t s_pad_hold, s_pad_prev;
static float s_pad_stick[4];

int dev_enabled;

static uint8_t *G(uint32_t a) { return H->membase + a; }

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static void put_be32(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static void put_bef(uint8_t *p, float f) { uint32_t u; memcpy(&u, &f, 4); put_be32(p, u); }

int dev_hook_hit(uint32_t addr, cemu_probe_cpu *cpu)
{
    int mine = 0;
    pthread_mutex_lock(&s_mtx);
    for (int i = 0; i < MAX_DEV_HOOKS; i++) {
        if (s_hooks[i].addr != addr || s_hooks[i].left <= 0) continue;
        mine = 1;
        if (s_nhits < MAX_HITS) {
            dev_hit *h = &s_hits[s_nhits++];
            h->pc = addr;
            h->lr = H->get_spr(cpu, CEMU_PROBE_SPR_LR);
            h->ctr = H->get_spr(cpu, CEMU_PROBE_SPR_CTR);
            h->thread = H->current_thread();
            for (int r = 0; r < 32; r++) h->gpr[r] = H->get_gpr(cpu, r);
            for (int r = 0; r < 8; r++) h->fpr[r] = H->get_fpr(cpu, r + 1);
            // back chain: [sp] = caller's sp, [caller sp + 4] = saved LR
            uint32_t sp = h->gpr[1];
            for (int k = 0; k < 12; k++) {
                h->bt[k] = 0;
                if (sp < 0x10000000 || sp >= 0x50000000) continue;
                sp = be32(G(sp));
                if (sp < 0x10000000 || sp >= 0x50000000) continue;
                h->bt[k] = be32(G(sp + 4));
            }
        }
        if (--s_hooks[i].left == 0) s_hooks[i].addr = 0;   // the trap stays (see "unhook")
    }
    pthread_mutex_unlock(&s_mtx);
    return mine;
}

void dev_on_vpad(int channel, uint8_t *st)
{
    if (channel != 0) return;
    pthread_mutex_lock(&s_mtx);
    s_frames++;
    if (s_pad_on) {
        put_be32(st + 0x00, s_pad_hold);
        put_be32(st + 0x04, s_pad_hold & ~s_pad_prev);
        put_be32(st + 0x08, s_pad_prev & ~s_pad_hold);
        for (int i = 0; i < 4; i++) put_bef(st + 0x0C + 4 * i, s_pad_stick[i]);
        s_pad_prev = s_pad_hold;
    }
    if (s_step_left > 0 && --s_step_left == 0) { s_frozen = 1; s_step_left = -1; }
    while (s_frozen) {
        s_parked = 1;
        pthread_cond_broadcast(&s_cond);
        pthread_cond_wait(&s_cond, &s_mtx);
    }
    s_parked = 0;
    pthread_mutex_unlock(&s_mtx);
}

static void reply(FILE *o, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void reply(FILE *o, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(o, fmt, ap);
    va_end(ap);
    fputc('\n', o);
    fflush(o);
}

static void wait_parked(void)
{
    // wait (bounded) until the emulation thread is parked, so the reply means "frozen"
    for (int i = 0; i < 400 && !s_parked; i++) {
        pthread_mutex_unlock(&s_mtx);
        usleep(5000);
        pthread_mutex_lock(&s_mtx);
    }
}

static void sym_cb(uint32_t addr, const char *lib, const char *name, void *ctx)
{
    fprintf((FILE *)ctx, "%08x %s %s\n", addr, lib ? lib : "?", name ? name : "?");
}

static void handle(FILE *o, char *line)
{
    char *tok[8];
    int n = 0;
    char *save = NULL;
    for (char *t = strtok_r(line, " \t\r\n", &save); t && n < 8; t = strtok_r(NULL, " \t\r\n", &save)) tok[n++] = t;
    if (!n) { reply(o, "err empty"); return; }
    const char *c = tok[0];
    // Guest ranges Cemu maps (code/data from 0x01000000, MEM2 up to 0x50000000): anything else
    // would fault the host.
#define DEV_IN_RANGE(a, len) ((a) >= 0x01000000u && (uint64_t)(a) + (len) <= 0x50000000u)
    if (!strcmp(c, "r") && n == 3) {
        uint32_t a = strtoul(tok[1], 0, 0), len = strtoul(tok[2], 0, 0);
        if (len > 1 << 20) { reply(o, "err too long"); return; }
        if (!DEV_IN_RANGE(a, len)) { reply(o, "err range"); return; }
        char *buf = malloc(len * 2 + 1);
        for (uint32_t i = 0; i < len; i++) sprintf(buf + 2 * i, "%02x", G(a)[i]);
        buf[len * 2] = 0;
        reply(o, "%s", buf);
        free(buf);
    } else if (!strcmp(c, "w") && n == 3) {
        uint32_t a = strtoul(tok[1], 0, 0);
        size_t len = strlen(tok[2]) / 2;
        if (!DEV_IN_RANGE(a, len)) { reply(o, "err range"); return; }
        for (size_t i = 0; i < len; i++) { unsigned v; sscanf(tok[2] + 2 * i, "%2x", &v); G(a)[i] = (uint8_t)v; }
        reply(o, "ok");
    } else if (!strcmp(c, "dump") && n == 4) {
        uint32_t a = strtoul(tok[1], 0, 0), len = strtoul(tok[2], 0, 0);
        if (!DEV_IN_RANGE(a, len)) { reply(o, "err range"); return; }
        FILE *f = fopen(tok[3], "wb");
        if (!f) { reply(o, "err open"); return; }
        fwrite(G(a), 1, len, f);
        fclose(f);
        reply(o, "ok");
    } else if (!strcmp(c, "pad") && n == 6) {
        pthread_mutex_lock(&s_mtx);
        s_pad_on = 1;
        s_pad_hold = strtoul(tok[1], 0, 16);
        for (int i = 0; i < 4; i++) s_pad_stick[i] = strtof(tok[2 + i], 0);
        pthread_mutex_unlock(&s_mtx);
        reply(o, "ok");
    } else if (!strcmp(c, "padoff")) {
        pthread_mutex_lock(&s_mtx);
        s_pad_on = 0;
        pthread_mutex_unlock(&s_mtx);
        reply(o, "ok");
    } else if (!strcmp(c, "hook") && n >= 2) {
        uint32_t a = strtoul(tok[1], 0, 0);
        int max = n >= 3 ? atoi(tok[2]) : 64, slot = -1;
        pthread_mutex_lock(&s_mtx);
        for (int i = 0; i < MAX_DEV_HOOKS; i++) if (s_hooks[i].addr == 0 || s_hooks[i].addr == a) { slot = i; break; }
        if (slot >= 0) { s_hooks[slot].addr = a; s_hooks[slot].left = max; }
        pthread_mutex_unlock(&s_mtx);
        if (slot < 0) { reply(o, "err full"); return; }
        H->add_hook(a);
        reply(o, "ok");
    } else if (!strcmp(c, "unhook") && n == 2) {
        uint32_t a = strtoul(tok[1], 0, 0);
        pthread_mutex_lock(&s_mtx);
        for (int i = 0; i < MAX_DEV_HOOKS; i++) if (s_hooks[i].addr == a) s_hooks[i].addr = 0;
        pthread_mutex_unlock(&s_mtx);
        // The trap stays: the probe may hook the same address itself (removing it would silently
        // stop the tracer or the menu driver). A disarmed trap is passed on to the probe.
        reply(o, "ok");
    } else if (!strcmp(c, "hits")) {
        pthread_mutex_lock(&s_mtx);
        for (int i = 0; i < s_nhits; i++) {
            dev_hit *h = &s_hits[i];
            fprintf(o, "pc=%08x lr=%08x ctr=%08x th=%08x", h->pc, h->lr, h->ctr, h->thread);
            for (int r = 0; r < 32; r++) fprintf(o, " r%d=%08x", r, h->gpr[r]);
            for (int r = 0; r < 8; r++) fprintf(o, " f%d=%.9g", r + 1, h->fpr[r]);
            for (int k = 0; k < 12; k++) fprintf(o, " b%d=%08x", k, h->bt[k]);
            fputc('\n', o);
        }
        s_nhits = 0;
        pthread_mutex_unlock(&s_mtx);
        reply(o, "end");
    } else if (!strcmp(c, "freeze")) {
        pthread_mutex_lock(&s_mtx);
        s_frozen = 1;
        wait_parked();
        int p = s_parked;
        pthread_mutex_unlock(&s_mtx);
        reply(o, p ? "ok" : "err not parked");
    } else if (!strcmp(c, "thaw")) {
        pthread_mutex_lock(&s_mtx);
        s_frozen = 0;
        pthread_cond_broadcast(&s_cond);
        pthread_mutex_unlock(&s_mtx);
        reply(o, "ok");
    } else if (!strcmp(c, "step") && n == 2) {
        pthread_mutex_lock(&s_mtx);
        s_step_left = atol(tok[1]);
        s_frozen = 0;
        pthread_cond_broadcast(&s_cond);
        for (int i = 0; i < 2000 && !(s_frozen && s_parked); i++) {
            pthread_mutex_unlock(&s_mtx);
            usleep(5000);
            pthread_mutex_lock(&s_mtx);
        }
        int p = s_parked;
        pthread_mutex_unlock(&s_mtx);
        reply(o, p ? "ok" : "err timeout");
    } else if (!strcmp(c, "frames")) {
        reply(o, "%ld", s_frames);
    } else if (!strcmp(c, "syms") && n == 2) {
        FILE *f = fopen(tok[1], "w");
        if (!f) { reply(o, "err open"); return; }
        int cnt = H->for_each_symbol(sym_cb, f);
        fclose(f);
        reply(o, "%d", cnt);
    } else if (!strcmp(c, "quit")) {
        reply(o, "ok");
        H->quit(0);
    } else {
        reply(o, "err unknown");
    }
}

static void *client(void *arg)
{
    int s = (int)(intptr_t)arg;
    FILE *in = fdopen(s, "r"), *out = fdopen(dup(s), "w");
    char *line = malloc(1 << 16);
    while (fgets(line, 1 << 16, in)) handle(out, line);
    free(line);
    fclose(in);
    fclose(out);
    return NULL;
}

static void *server(void *arg)
{
    int port = (int)(intptr_t)arg;
    int ls = socket(AF_INET, SOCK_STREAM, 0), one = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in sa = { .sin_family = AF_INET, .sin_port = htons(port), .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    if (bind(ls, (struct sockaddr *)&sa, sizeof sa) || listen(ls, 4)) { perror("devserver"); return NULL; }
    for (;;) {
        int s = accept(ls, NULL, NULL);
        if (s < 0) continue;
        pthread_t t;
        pthread_create(&t, NULL, client, (void *)(intptr_t)s);
        pthread_detach(t);
    }
    return NULL;
}

void dev_start(const cemu_probe_host *host, int port)
{
    pthread_t t;
    H = host;
    dev_enabled = 1;
    pthread_create(&t, NULL, server, (void *)(intptr_t)port);
    pthread_detach(t);
    fprintf(stderr, "[probe] dev server on 127.0.0.1:%d\n", port);
}
