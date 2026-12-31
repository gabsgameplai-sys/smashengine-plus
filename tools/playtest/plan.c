// plan.c — the playtest launcher's logic without a window (plan.h).
#include "plan.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *const kPtGameKeys[PT_GAMES] = { "ssb64", "melee", "brawl", "sm4sh", "ultimate" };
const char *const kPtGameNames[PT_GAMES] = { "Super Smash Bros. (N64)", "Melee", "Brawl", "Smash 4 (Wii U)", "Ultimate" };
const char *const kPtEmulators[PT_GAMES] = { "mupen64plus", "Dolphin", "Dolphin", "Cemu", "Eden" };

int pt_game_parse(const char *key)
{
    for (int g = 0; g < PT_GAMES; g++)
        if (key && !strcmp(key, kPtGameKeys[g])) return g;
    return -1;
}

// ------------------------------------------------------------------------------------------------------------ layout

void pt_layout(PtRect u, int titlebar, PtLayout *out)
{
    int top_h = u.h / 2, bot_h = u.h - top_h;
    int content_h = top_h - titlebar;
    int w = content_h > 0 ? (content_h * 16 + 8) / 9 : u.w / 2;
    if (w > u.w * 2 / 3) w = u.w * 2 / 3;
    out->engine = (PtRect){ u.x, u.y, w, top_h };
    out->emu = (PtRect){ u.x, u.y + top_h, w, bot_h };
    out->launcher = (PtRect){ u.x + w, u.y, u.w - w, u.h };
}

PtRect pt_content(PtRect f, int titlebar)
{
    return (PtRect){ f.x, f.y + titlebar, f.w, f.h - titlebar };
}

// ----------------------------------------------------------------------------------------------------------- session

void pt_session_defaults(PtSession *s)
{
    memset(s, 0, sizeof *s);
    s->game = PT_MELEE;
    s->emu_cpu = -1;
    s->dsu_port = 26760;
    s->arrange = true;
    s->mute_emu = true;   // (the player plays with the emulator muted)
}

int pt_control_port(const PtSession *s)
{
    return (s->dsu_port ? s->dsu_port : 26760) + 2;
}

static bool add(PtArgv *v, const char *a)
{
    if (v->n >= PT_ARGV_MAX || strlen(a) >= PT_ARG_LEN) return false;
    snprintf(v->a[v->n++], PT_ARG_LEN, "%s", a);
    return true;
}

static bool add2(PtArgv *v, const char *a, const char *b)
{
    return add(v, a) && add(v, b);
}

static void rect_str(PtRect r, char *out, size_t n)
{
    snprintf(out, n, "%d,%d,%d,%d", r.x, r.y, r.w, r.h);
}

bool pt_session_argv(const PtSession *s, const char *python, const char *smdev, PtArgv *v)
{
    v->n = 0;
    if (s->game < 0 || s->game >= PT_GAMES || !s->fighter[0]) return false;
    char num[64];
    bool ok = add(v, python) && add(v, smdev) && add(v, "verify") && add(v, kPtGameKeys[s->game]) && add(v, s->fighter);
    if (s->opponent[0]) ok = ok && add2(v, "--opponent", s->opponent);
    if (s->opponents[0]) ok = ok && add2(v, "--opponents", s->opponents);
    if (s->stage[0]) ok = ok && add2(v, "--stage", s->stage);
    if (s->solo) ok = ok && add(v, "--solo");
    if (s->dummies) ok = ok && add(v, "--dummies");
    if (s->rotate || s->rotate_list[0]) ok = ok && add(v, "--rotate");
    if (s->rotate_list[0]) ok = ok && add2(v, "--rotate-list", s->rotate_list);
    if (s->rotate && s->rotate_cpus) ok = ok && add(v, "--rotate-cpus");
    if (s->human2) ok = ok && add2(v, "--human-port", "2");
    // (the emulator's CPU level only exists on SSB64's, Melee's and Brawl's route; smdev ignores it elsewhere (Ultimate's CPU has no level yet); with "P2 is
    // pad 2" the emulator's P2 is pad 2 as well)
    if (s->emu_cpu >= 0 && s->game <= PT_BRAWL && !s->human2) {
        snprintf(num, sizeof num, "%d", s->emu_cpu);
        ok = ok && add2(v, "--emu-cpu", num);
    }
    if (s->bots_on) ok = ok && add(v, "--bots-on");
    if (s->mute_emu) ok = ok && add2(v, "--mute", "emu");
    if (s->start == 1) ok = ok && add2(v, "--start", "engine");
    else if (s->start == 2) ok = ok && add2(v, "--start", "mirror");
    if (s->dsu_port && s->dsu_port != 26760) {
        snprintf(num, sizeof num, "%d", s->dsu_port);
        ok = ok && add2(v, "--dsu-port", num);
    }
    if (s->arrange) {
        rect_str(s->layout.engine, num, sizeof num);
        ok = ok && add2(v, "--engine-window", num);
        rect_str(s->layout.emu, num, sizeof num);
        ok = ok && add2(v, "--emu-window", num);
    }
    if (s->record) ok = ok && add(v, "--record");
    if (s->fake[0]) ok = ok && add2(v, "--fake", s->fake);
    if (s->headless) ok = ok && add(v, "--headless");
    if (s->seconds > 0) {
        snprintf(num, sizeof num, "%g", s->seconds);
        ok = ok && add2(v, "--seconds", num);
    }
    if (s->no_emulator) ok = ok && add(v, "--no-emulator");
    if (s->no_engine) ok = ok && add(v, "--no-engine");
    if (s->dry_run) ok = ok && add(v, "--dry-run");
    if (s->warm && pt_pool_game(s->game)) ok = ok && add(v, "--warm");
    return ok;
}

void pt_argv_join(const PtArgv *v, char *out, size_t n)
{
    size_t k = 0;
    if (n) out[0] = 0;
    for (int i = 0; i < v->n && k + 1 < n; i++) {
        const char *a = v->a[i];
        bool plain = a[0] != 0;
        for (const char *p = a; *p; p++)
            if (!strchr("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_./:,=+@%", *p)) plain = false;
        int w = plain ? snprintf(out + k, n - k, "%s%s", i ? " " : "", a) : snprintf(out + k, n - k, "%s'%s'", i ? " " : "", a);
        if (w < 0) break;
        k += (size_t)w;
    }
    if (k >= n && n) out[n - 1] = 0;
}

int pt_queue(const PtSession *base, unsigned games, unsigned has_fighter, PtSession *out, int max)
{
    int k = 0;
    for (int g = 0; g < PT_GAMES && k < max; g++) {
        if (!(games & (1u << g)) || !(has_fighter & (1u << g))) continue;
        out[k] = *base;
        out[k].game = g;
        out[k].opponents[0] = 0;   // (drawn per session: never the tested game's own)
        out[k].stage[0] = 0;       // (stage names are per game)
        k++;
    }
    return k;
}

int pt_fighter_queue(const PtSession *base, const char *const *ids, int nids, int start, PtSession *out, int max)
{
    int k = 0;
    for (int i = start < 0 ? 0 : start; i < nids && k < max; i++) {
        out[k] = *base;
        snprintf(out[k].fighter, sizeof out[k].fighter, "%s", ids[i]);
        k++;
    }
    return k;
}

// ------------------------------------------------------------------------------------------------------- warm pool

const char *const kPtPoolNames[PT_POOL_STATES] = { "", "starting", "booting", "ready", "in use", "stopping", "failed" };

bool pt_pool_game(int game)
{
    return game == PT_ULTIMATE || game == PT_SM4SH;
}

int pt_pool_depth_for(const PtPoolItem *it, int n, int cur, const int depth[PT_GAMES])
{
    for (int i = cur < 0 ? 0 : cur + 1; i < n; i++)
        if (it[i].waiting) return it[i].game >= 0 && it[i].game < PT_GAMES ? depth[it[i].game] : 0;
    return 0;
}

int pt_pool_want(const PtPoolItem *it, int n, int cur, int depth, bool *want)
{
    int k = 0;
    for (int i = 0; i < n; i++) {
        bool in_window = cur < 0 ? i <= depth : i > cur && i <= cur + depth;
        want[i] = in_window && it[i].waiting && pt_pool_game(it[i].game);
        k += want[i];
    }
    return k;
}

int pt_parse_warm_line(const char *line, int *slot)
{
    if (!strncmp(line, "warm: slot ", 11)) {
        if (slot) *slot = atoi(line + 11);
        return PT_POOL_BOOTING;
    }
    if (!strncmp(line, "warm: ready", 11)) return PT_POOL_READY;
    if (!strncmp(line, "warm: stopped", 13)) return PT_POOL_NONE;
    if (!strncmp(line, "warm: the emulator side ended", 29)) return PT_POOL_FAILED;
    if (!strncmp(line, "warm ", 5) && strstr(line, ": booting")) return PT_POOL_BOOTING;
    return -1;
}

bool pt_pool_may_start(const PtPoolItem *it, int n, bool cur_booting, int stopping)
{
    if (cur_booting || stopping > 0) return false;
    for (int i = 0; i < n; i++)
        if (it[i].pool == PT_POOL_STARTING || it[i].pool == PT_POOL_BOOTING) return false;
    return true;
}

void pt_parse_park_out(const char *text, PtParkProgress *p)
{
    memset(p, 0, sizeof *p);
    for (const char *ln = text; ln && *ln;) {
        const char *end = strchr(ln, '\n');
        size_t len = end ? (size_t)(end - ln) : strlen(ln);
        char line[512];
        snprintf(line, sizeof line, "%.*s", (int)(len < sizeof line ? len : sizeof line - 1), ln);
        const char *m = strstr(line, "park: ");
        if (m) {
            m += 6;
            if ((!strncmp(m, "Eden ", 5) || !strncmp(m, "Cemu ", 5)) && strstr(m, " booting in slot ")) {
                p->launched = true;
                p->cold = strstr(m, "first boot") != NULL;
            } else if (!strncmp(m, "step ", 5)) {   // "step NAME (one or more words) T s"
                const char *name = m + 5, *s_unit = strrchr(name, ' ');
                const char *t = s_unit;
                while (t && t > name && t[-1] != ' ') t--;
                if (s_unit && t > name) {
                    snprintf(p->step, sizeof p->step, "%.*s", (int)(t - 1 - name), name);
                    p->step_t = atof(t);
                }
            } else if (!strncmp(m, "retry:", 6)) {
                p->retries++;
                p->step[0] = 0;
                p->step_t = 0;
                p->ready = false;
            } else if (!strncmp(m, "ready", 5)) {
                p->ready = true;
                if (p->gone) p->started = true;
            } else if (!strncmp(m, "go (", 4)) {
                p->gone = true;
                if (p->ready) p->started = true;
            } else if (!strncmp(m, "the match started", 17)) {
                p->started = true;
            }
            if (strstr(m, "the boot failed twice")) p->failed = true;
        }
        ln = end ? end + 1 : NULL;
    }
}

bool pt_park_booting(const PtParkProgress *p)
{
    return p->launched && !p->ready && !p->started && !p->failed;
}

void pt_park_describe(const PtParkProgress *p, double for_s, char *out, size_t n)
{
    static const struct { const char *step, *says; } kSteps[] = {
        { "plugin", "game starting" }, { "system startup", "game starting" }, { "lua2cpp_common", "game starting" },
        { "game loaded", "game starting" },   // (Cemu: emu_match.py Park.CEMU_BOOT_STEPS)
        { "title", "title screen" }, { "demo taken over", "match loading" }, { "match built", "match loading" },
        { "first fighter frame", "at the match start" },
    };
    if (p->failed) {
        snprintf(out, n, "boot failed twice");
        return;
    }
    if (p->started) {
        snprintf(out, n, "match running");
        return;
    }
    if (p->ready) {
        snprintf(out, n, "ready");
        return;
    }
    if (!p->launched) {
        snprintf(out, n, "starting");
        return;
    }
    const char *says = p->cold ? "building pipelines (the slot's first boot: about a minute more)" : "building pipelines";
    for (size_t i = 0; i < sizeof kSteps / sizeof kSteps[0]; i++)
        if (!strcmp(p->step, kSteps[i].step)) says = kSteps[i].says;
    snprintf(out, n, "booting %.0f s%s: %s", for_s < 0 ? 0.0 : for_s, p->retries ? " (retried)" : "", says);
}

// ----------------------------------------------------------------------------------------------------------- reading

static void copy_trim(char *dst, size_t n, const char *src)
{
    snprintf(dst, n, "%s", src);
    size_t l = strlen(dst);
    while (l && (dst[l - 1] == '\n' || dst[l - 1] == '\r' || dst[l - 1] == ' ')) dst[--l] = 0;
}

int pt_parse_output_line(const char *line, char *path, size_t n)
{
    const char *p;
    if (!strncmp(line, "verify ", 7) && (p = strstr(line, ": session ")) != NULL) {
        copy_trim(path, n, p + 10);
        return 1;
    }
    if (!strncmp(line, "session over:", 13) && (p = strstr(line, "session folder ")) != NULL) {
        copy_trim(path, n, p + 15);
        return 2;
    }
    return 0;
}

// "key=value" from a space-separated reply
static bool field(const char *reply, const char *key, char *out, size_t n)
{
    size_t kl = strlen(key);
    for (const char *p = reply; (p = strstr(p, key)) != NULL; p += kl) {
        if ((p == reply || p[-1] == ' ') && p[kl] == '=') {
            p += kl + 1;
            size_t i = 0;
            while (p[i] && p[i] != ' ' && p[i] != '\n' && i + 1 < n) out[i] = p[i], i++;
            out[i] = 0;
            return true;
        }
    }
    return false;
}

bool pt_parse_status(const char *reply, PtRouterStatus *st)
{
    memset(st, 0, sizeof *st);
    if (strncmp(reply, "ok ", 3)) return false;
    char v[32];
    if (!field(reply, "mode", st->mode, sizeof st->mode)) return false;
    if (field(reply, "markers", v, sizeof v)) st->markers = (unsigned)strtoul(v, NULL, 10);
    field(reply, "source", st->source, sizeof st->source);
    field(reply, "adapter", st->adapter, sizeof st->adapter);
    field(reply, "why", st->why, sizeof st->why);
    if (field(reply, "ports", v, sizeof v))
        for (int i = 0; i < 4 && v[i]; i++) st->ports[i] = v[i] == '1';
    if (field(reply, "reports", v, sizeof v)) st->reports = strtoull(v, NULL, 10);
    if (field(reply, "engine_clients", v, sizeof v)) st->engine_clients = atoi(v);
    if (field(reply, "n64_clients", v, sizeof v)) st->n64_clients = atoi(v);
    if (field(reply, "probe_clients", v, sizeof v)) st->probe_clients = atoi(v);
    if (field(reply, "rotate", v, sizeof v)) st->has_rotate = true, st->rotate = atoi(v);
    if (field(reply, "dsu_clients", v, sizeof v)) st->dsu_clients = atoi(v);
    field(reply, "cpus", st->cpus, sizeof st->cpus);
    field(reply, "emu_cpus", st->emu_cpus, sizeof st->emu_cpus);
    field(reply, "speed", st->speed, sizeof st->speed);
    if (field(reply, "paused", v, sizeof v)) st->paused = v[0] == '1';
    field(reply, "sound_engine", st->sound_engine, sizeof st->sound_engine);
    field(reply, "sound_emu", st->sound_emu, sizeof st->sound_emu);
    st->ok = true;
    return true;
}

// a JSON string or number value after "key": (the router writes its log itself: flat objects, no escapes)
static bool jfield(const char *line, const char *key, char *out, size_t n)
{
    char pat[40];
    snprintf(pat, sizeof pat, "\"%s\":", key);
    const char *p = strstr(line, pat);
    if (!p) return false;
    p += strlen(pat);
    size_t i = 0;
    if (*p == '"') {
        p++;
        while (p[i] && p[i] != '"' && i + 1 < n) out[i] = p[i], i++;
    } else {
        while (p[i] && p[i] != ',' && p[i] != '}' && i + 1 < n) out[i] = p[i], i++;
    }
    out[i] = 0;
    return true;
}

bool pt_parse_marker(const char *line, PtMarker *m)
{
    memset(m, 0, sizeof *m);
    char v[40];
    if (!strstr(line, "\"ev\":\"marker\"")) return false;
    if (!jfield(line, "n", v, sizeof v)) return false;
    m->n = (unsigned)strtoul(v, NULL, 10);
    if (jfield(line, "t", v, sizeof v)) m->t = strtod(v, NULL);
    jfield(line, "mode", m->mode, sizeof m->mode);
    jfield(line, "by", m->by, sizeof m->by);
    jfield(line, "note", m->note, sizeof m->note);
    return true;
}
