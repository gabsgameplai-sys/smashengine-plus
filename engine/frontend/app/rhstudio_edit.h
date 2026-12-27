// rhstudio_edit.h — the rhythm studio's Takes screen editing that needs no window (FRONTEND.md "The rhythm studio"): chart notes copied
// and pasted at an offset, and the takes' collapsed state file. Presentation tooling: nothing here reaches a chart's play, a session, the
// sim or netplay.
//
// A note type N here is any struct with `double ms; int lane; bool sel; double hold;` (the studio's ENote): the templates copy whole notes,
// so fields a note gains later travel with copy / paste untouched.
//
// The collapsed state lives beside the takes as <chart>.takes/state.toml (never inside a take or the chart):
//
//   # The rhythm studio's takes screen: ...
//   format = 1
//   collapsed = [4, 7, 9]      # the take numbers folded into the "Collapsed" group
//   collapsed_open = false     # the group shown expanded
#pragma once
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

extern "C" {
#include "rhythm_take.h"
}

namespace rhedit {

// Notes on one lane closer than this are one note (as the studio's "Add to chart": note_add_unique).
constexpr double kSameMs = 1.0;

// ms on the grid of `div` per beat of the beat map (rh_grid_snap) when snap is on, div >= 1 and there are two beats or more; else as is.
double snap(double ms, const double *beats, int nb, int div, bool on);
// A song ms as a fractional beat of the beat map (past either end the nearest interval carries on) and back. Fewer than two beats: 500 ms
// a beat (120 BPM) from 0.
double ms_to_beat(double ms, const double *beats, int nb);
double beat_to_ms(double beat, const double *beats, int nb);
// The offset that moves a note at first_ms by `nbeats` beats along the beat map (the whole paste moves by it, so its spacing is kept).
double beats_offset(double first_ms, double nbeats, const double *beats, int nb);
// Duplicate's offset for notes spanning [first_ms, last_ms]: the copy starts on the beat after the selection's last note, at the first
// note's phase in its beat (whole beats: floor(span in beats) + 1), so a bar of notes repeats as the next bar.
double dup_offset(double first_ms, double last_ms, const double *beats, int nb);

// The notes as a clipboard: in time order (then lane), one per lane within kSameMs, times relative to the first (which is 0), deselected.
template <class N> std::vector<N> clip_from(std::vector<N> v)
{
    std::stable_sort(v.begin(), v.end(), [](const N &a, const N &b) { return a.ms < b.ms || (a.ms == b.ms && a.lane < b.lane); });
    std::vector<N> o;
    for (N &e : v) {
        bool dup = false;
        for (const N &k : o) dup = dup || (k.lane == e.lane && std::fabs(k.ms - e.ms) < kSameMs);
        if (!dup) o.push_back(std::move(e));
    }
    if (!o.empty()) {
        const double t0 = o.front().ms;
        for (N &e : o) e.ms -= t0, e.sel = false;
    }
    return o;
}

// The D-pad padding on notes (rh_notes_merge_dpad): D-pad notes closer than pad_ms to the one kept before them are merged into it. Sorts
// v; returns how many were merged. The kept notes keep their other fields (sel among them).
template <class N> int merge_dpad(std::vector<N> &v, double pad_ms, double hold_min)
{
    std::stable_sort(v.begin(), v.end(), [](const N &a, const N &b) { return a.ms < b.ms || (a.ms == b.ms && a.lane < b.lane); });
    std::vector<RhTakeNote> t;
    for (const N &e : v) t.push_back(RhTakeNote{ e.ms, (u8)e.lane, e.hold });
    s32 m = 0;
    const s32 n = rh_notes_merge_dpad(t.data(), (s32)t.size(), pad_ms, hold_min, &m);
    if (!m) return 0;
    std::vector<N> o;
    size_t k = 0;
    for (N &e : v)   // (the kept ones, in order)
        if (k < (size_t)n && e.ms == t[k].ms && e.lane == t[k].lane) e.hold = t[k].hold_ms, o.push_back(std::move(e)), k++;
    v = std::move(o);
    return m;
}

struct PasteResult {
    int pasted = 0;     // clipboard notes placed
    int replaced = 0;   // chart notes they replaced (same lane within kSameMs)
    int dropped = 0;    // clipboard notes that would land before the song's start (not placed)
    int merged = 0;     // D-pad notes merged by the padding afterwards (merge_dpad)
};

// The clipboard into `chart` with its first note at first_at (each note at first_at + its relative ms): a chart note on the same lane
// within kSameMs of a pasted one is replaced by it; then the D-pad padding (pad_ms, hold_min: merge_dpad). The pasted notes are the
// selection afterwards (every other chart note deselected); chart ends sorted.
template <class N> PasteResult paste(std::vector<N> &chart, const std::vector<N> &clip, double first_at, double pad_ms, double hold_min)
{
    PasteResult r;
    for (N &e : chart) e.sel = false;
    for (const N &c : clip) {
        N e = c;
        e.ms = first_at + c.ms;
        if (e.ms < 0.0) {
            r.dropped++;
            continue;
        }
        const size_t before = chart.size();
        chart.erase(std::remove_if(chart.begin(), chart.end(), [&](const N &k) { return !k.sel && k.lane == e.lane && std::fabs(k.ms - e.ms) < kSameMs; }),
                    chart.end());
        r.replaced += (int)(before - chart.size());
        e.sel = true;
        chart.push_back(std::move(e));
        r.pasted++;
    }
    r.merged = merge_dpad(chart, pad_ms, hold_min);
    return r;
}

// --- shifting a take (the latency it was recorded with corrected) -----------------------------------------------------------------------
// A take's hits are in song ms: the heard clock at the hit less latency_ms x speed (rh_take_song_ms). Re-timing a take to another latency
// moves every hit by -(new - old) x speed song ms (the latency is ms of the player's time, in which a 0.8x song moves 0.8 of it): a take
// recorded at latency 0 whose output really lags 50 ms moves 50 ms earlier at 1x, 40 ms at 0.8x.
double latency_shift_ms(float take_latency_ms, float take_speed, float new_latency_ms);
// Every hit of `t` moved by d_ms song ms (+ later; the lead-in's negative times too; a hold keeps its length, so its release moves with it),
// and its latency_ms made what it would have been recorded with to give those times (latency_ms - d_ms / speed), so the shift is never
// applied twice: a take re-timed to latency L reads latency_ms L afterwards. The notes stay in order.
void take_shift(RhTake *t, double d_ms);
// A take's notes and latency as they were (the takes screen's undo: a shift restored by take_restore). Matches its take by id.
struct TakeSnap {
    int id = 0;
    float latency_ms = 0.0F;
    std::vector<RhTakeNote> notes;
};
TakeSnap take_snap(const RhTake &t);
// `t` given back the snapshot's notes and latency (its note count may change: t's array grown). False: another take's snapshot, or no memory.
bool take_restore(RhTake *t, const TakeSnap &s);

// --- the collapsed state (<chart>.takes/state.toml) ---------------------------------------------------------------------------------
struct TakesState {
    std::vector<int> collapsed;   // take numbers (RhTake.id), ascending, each once
    bool open = false;            // the "Collapsed" group shown expanded
};
std::string takes_state_text(const TakesState &s);
// Parsed into *s. False: doesn't parse, or a newer format (err says which line).
bool takes_state_parse(const std::string &text, TakesState *s, std::string *err);
// <path> read: a missing file is the empty state (true). False: unreadable or doesn't parse (err).
bool takes_state_load(const std::string &path, TakesState *s, std::string *err);
// <path> written atomically (<path>.tmp renamed over it); nothing collapsed and the group closed removes the file. False: can't write.
bool takes_state_save(const TakesState &s, const std::string &path, std::string *err);

} // namespace rhedit
