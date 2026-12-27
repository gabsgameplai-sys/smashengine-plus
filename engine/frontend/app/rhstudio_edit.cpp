// rhstudio_edit.cpp — the rhythm studio's Takes screen editing that needs no window (rhstudio_edit.h).
#include "rhstudio_edit.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace rhedit {

double snap(double ms, const double *beats, int nb, int div, bool on)
{
    if (!on || div < 1 || nb < 2) return ms;
    return rh_grid_snap(beats, nb, div, ms);
}

double ms_to_beat(double ms, const double *beats, int nb)
{
    if (nb < 2) return ms / 500.0;
    int i = (int)(std::upper_bound(beats, beats + nb, ms) - beats) - 1;   // the interval [beats[i], beats[i+1]] (the end ones carry on)
    i = std::max(0, std::min(nb - 2, i));
    const double len = beats[i + 1] - beats[i];
    return i + (len > 0.0 ? (ms - beats[i]) / len : 0.0);
}

double beat_to_ms(double beat, const double *beats, int nb)
{
    if (nb < 2) return beat * 500.0;
    const int i = std::max(0, std::min(nb - 2, (int)std::floor(beat)));
    return beats[i] + (beat - i) * (beats[i + 1] - beats[i]);
}

double beats_offset(double first_ms, double nbeats, const double *beats, int nb)
{
    return beat_to_ms(ms_to_beat(first_ms, beats, nb) + nbeats, beats, nb) - first_ms;
}

double dup_offset(double first_ms, double last_ms, const double *beats, int nb)
{
    const double span = ms_to_beat(last_ms, beats, nb) - ms_to_beat(first_ms, beats, nb);
    return beats_offset(first_ms, std::floor(span + 1e-6) + 1.0, beats, nb);
}

double latency_shift_ms(float take_latency_ms, float take_speed, float new_latency_ms)
{
    return -((double)new_latency_ms - (double)take_latency_ms) * (double)take_speed;
}

void take_shift(RhTake *t, double d_ms)
{
    for (s32 i = 0; i < t->n; i++) t->note[i].ms += d_ms;   // (hold_ms is a length: the release moves with the press)
    const double sp = t->speed > 0.0F ? (double)t->speed : 1.0;
    t->latency_ms = (float)((double)t->latency_ms - d_ms / sp);
}

TakeSnap take_snap(const RhTake &t)
{
    TakeSnap s;
    s.id = (int)t.id, s.latency_ms = t.latency_ms;
    s.notes.assign(t.note, t.note + t.n);
    return s;
}

bool take_restore(RhTake *t, const TakeSnap &s)
{
    if ((int)t->id != s.id) return false;
    if ((s32)s.notes.size() > t->cap) {
        RhTakeNote *nn = (RhTakeNote *)realloc(t->note, s.notes.size() * sizeof *nn);
        if (!nn) return false;
        t->note = nn, t->cap = (s32)s.notes.size();
    }
    if (!s.notes.empty()) memcpy(t->note, s.notes.data(), s.notes.size() * sizeof *t->note);
    t->n = (s32)s.notes.size();
    t->latency_ms = s.latency_ms;
    return true;
}

std::string takes_state_text(const TakesState &s)
{
    std::string t = "# The rhythm studio's takes screen (FRONTEND.md \"The rhythm studio\"): the takes folded into the \"Collapsed\" group.\n"
                    "format = 1\ncollapsed = [";
    for (size_t i = 0; i < s.collapsed.size(); i++) t += (i ? ", " : "") + std::to_string(s.collapsed[i]);
    t += "]   # take numbers\n";
    t += std::string("collapsed_open = ") + (s.open ? "true" : "false") + "   # the group shown expanded\n";
    return t;
}

namespace {
bool fail(std::string *err, int line, const char *what)
{
    if (err) *err = "line " + std::to_string(line) + ": " + what;
    return false;
}
} // namespace

bool takes_state_parse(const std::string &text, TakesState *s, std::string *err)
{
    TakesState o;
    int line = 1;
    bool in_list = false;   // inside a collapsed = [ ... ] spanning lines
    for (size_t at = 0; at < text.size(); line++) {
        size_t nl = text.find('\n', at);
        if (nl == std::string::npos) nl = text.size();
        std::string ln = text.substr(at, nl - at);
        at = nl + 1;
        const size_t hash = ln.find('#');
        if (hash != std::string::npos) ln.resize(hash);
        const char *p = ln.c_str();
        while (*p == ' ' || *p == '\t' || *p == '\r') p++;
        if (!*p) continue;
        if (!in_list) {
            if (*p == '[') {   // a table: nothing of ours is in one; the rest of the file is read past
                break;
            }
            const char *eq = strchr(p, '=');
            if (!eq) return fail(err, line, "expected key = value");
            std::string key(p, (size_t)(eq - p));
            while (!key.empty() && (key.back() == ' ' || key.back() == '\t')) key.pop_back();
            const char *v = eq + 1;
            while (*v == ' ' || *v == '\t') v++;
            if (key == "format") {
                const int f = atoi(v);
                if (f < 1) return fail(err, line, "format must be 1");
                if (f > 1) return fail(err, line, "a newer format than this build reads");
                continue;
            }
            if (key == "collapsed_open") {
                if (!strncmp(v, "true", 4)) o.open = true;
                else if (!strncmp(v, "false", 5)) o.open = false;
                else return fail(err, line, "collapsed_open must be true or false");
                continue;
            }
            if (key != "collapsed") continue;   // (an unknown key: read past)
            if (*v != '[') return fail(err, line, "collapsed must be a list of take numbers");
            p = v + 1;
            in_list = true;
        }
        for (;;) {   // the list's items on this line
            while (*p == ' ' || *p == '\t' || *p == ',' || *p == '\r') p++;
            if (!*p) break;
            if (*p == ']') {
                in_list = false;
                break;
            }
            char *end;
            const long n = strtol(p, &end, 10);
            if (end == p) return fail(err, line, "collapsed: expected a take number");
            if (n > 0 && std::find(o.collapsed.begin(), o.collapsed.end(), (int)n) == o.collapsed.end()) o.collapsed.push_back((int)n);
            p = end;
        }
    }
    if (in_list) return fail(err, line - 1, "collapsed: the list isn't closed");
    std::sort(o.collapsed.begin(), o.collapsed.end());
    *s = o;
    return true;
}

bool takes_state_load(const std::string &path, TakesState *s, std::string *err)
{
    *s = TakesState{};
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return true;
    std::string t;
    char b[4096];
    size_t n;
    while ((n = fread(b, 1, sizeof b, f)) > 0) t.append(b, n);
    const bool bad = ferror(f) != 0;
    fclose(f);
    if (bad) {
        if (err) *err = path + ": can't read";
        return false;
    }
    if (!takes_state_parse(t, s, err)) {
        if (err) *err = path + ": " + *err;
        return false;
    }
    return true;
}

bool takes_state_save(const TakesState &s, const std::string &path, std::string *err)
{
    if (s.collapsed.empty() && !s.open) {
        remove(path.c_str());
        return true;
    }
    const std::string tmp = path + ".tmp", t = takes_state_text(s);
    FILE *f = fopen(tmp.c_str(), "wb");
    bool ok = f && fwrite(t.data(), 1, t.size(), f) == t.size();
    if (f) ok = fclose(f) == 0 && ok;
    if (ok) ok = rename(tmp.c_str(), path.c_str()) == 0;
    if (!ok) {
        remove(tmp.c_str());
        if (err) *err = path + ": can't write";
    }
    return ok;
}

} // namespace rhedit
