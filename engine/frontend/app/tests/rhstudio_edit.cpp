// app_rhstudio_edit — the rhythm studio's Takes screen editing without a window (rhstudio_edit.h): the grid snap and the beat offsets a
// paste lands by, the clipboard, a paste replacing same-lane notes and keeping the rest, the D-pad padding applied to a paste, the
// pasted notes selected, the takes' collapsed state file (round trip, hand-edited files, errors, removed when empty), and a take shifted by a latency.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "rhstudio_edit.h"

static int fails;
#define CHECK(c, msg) do { if (!(c)) { printf("FAIL: %s\n", msg); fails++; } else printf("ok: %s\n", msg); } while (0)

// A note as the studio's (ENote's fields), plus one of its own: the templates must carry it.
struct N {
    double ms;
    int lane;
    bool sel;
    double hold;
    int tag;
};

static bool near(double a, double b) { return fabs(a - b) < 1e-6; }

static const N *find(const std::vector<N> &v, double ms, int lane)
{
    for (const N &e : v)
        if (e.lane == lane && fabs(e.ms - ms) < 0.01) return &e;
    return nullptr;
}

static bool exists(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0;
}

int main(void)
{
    auto lane = [](const char *n) { for (int l = 0; l < RH_LANES; l++) if (!strcmp(rh_lane_name(l), n)) return l; return -1; };
    const int A = lane("A"), B = lane("B"), X = lane("X"), DP = lane("DPAD");
    CHECK(A >= 0 && B >= 0 && X >= 0 && DP >= 0, "the lanes by name");
    // a 120 BPM beat map from 1 s, then 60 BPM from 5 s (beats 1000, 1500, ..., 5000, 6000, 7000)
    std::vector<double> beats;
    for (double t = 1000.0; t <= 5000.0; t += 500.0) beats.push_back(t);
    beats.push_back(6000.0), beats.push_back(7000.0);
    const double *bm = beats.data();
    const int nb = (int)beats.size();

    // the grid snap: on the 1/2 grid, off with alt, as is with no grid or no beat map
    CHECK(near(rhedit::snap(1260.0, bm, nb, 2, true), 1250.0), "snap: 1260 on the 1/2 grid is 1250");
    CHECK(near(rhedit::snap(1260.0, bm, nb, 2, false), 1260.0), "snap: alt (off) leaves 1260");
    CHECK(near(rhedit::snap(1260.0, bm, nb, 0, true), 1260.0), "snap: no grid leaves 1260");
    CHECK(near(rhedit::snap(1260.0, bm, 1, 2, true), 1260.0), "snap: no beat map leaves 1260");
    CHECK(near(rhedit::snap(5600.0, bm, nb, 4, true), 5500.0), "snap: in the 60 BPM part, 1/4 of its beat");

    // beats along the map: 4 beats from 1250 are 2 s; across the tempo change the slower beats count
    CHECK(near(rhedit::beats_offset(1250.0, 4.0, bm, nb), 2000.0), "beats offset: 4 beats at 120 BPM = 2000 ms");
    CHECK(near(rhedit::beats_offset(4500.0, 2.0, bm, nb), 1500.0), "beats offset: 2 beats across 120 -> 60 BPM = 1500 ms");
    CHECK(near(rhedit::beats_offset(1250.0, -1.0, bm, nb), -500.0), "beats offset: -1 beat");
    CHECK(near(rhedit::beats_offset(200.0, 1.0, nullptr, 0), 500.0), "beats offset: no beat map, a beat is 500 ms");
    CHECK(near(rhedit::beat_to_ms(rhedit::ms_to_beat(6400.0, bm, nb), bm, nb), 6400.0), "ms -> beat -> ms");
    CHECK(near(rhedit::ms_to_beat(500.0, bm, nb), -1.0), "before the map: its first interval carries on");
    // duplicate: on the beat after the last note, at the first's phase
    CHECK(near(rhedit::dup_offset(1000.0, 2500.0, bm, nb), 2000.0), "duplicate: 4 quarter notes repeat 4 beats on");
    CHECK(near(rhedit::dup_offset(1000.0, 1250.0, bm, nb), 500.0), "duplicate: notes in one beat repeat a beat on");
    CHECK(near(rhedit::dup_offset(1250.0, 1250.0, bm, nb), 500.0), "duplicate: one note, a beat on");

    // the clipboard: in order, one per lane within 1 ms, relative to the first, deselected, its own fields kept
    std::vector<N> sel = { { 2000.0, X, true, 0.0, 3 }, { 1500.0, A, true, 400.0, 1 }, { 1500.4, A, true, 0.0, 9 }, { 1750.0, B, true, 0.0, 2 } };
    std::vector<N> clip = rhedit::clip_from(sel);
    CHECK(clip.size() == 3, "clipboard: a doubled note (same lane, 0.4 ms) is one");
    CHECK(clip.size() == 3 && near(clip[0].ms, 0.0) && clip[0].lane == A && near(clip[0].hold, 400.0) && clip[0].tag == 1 && !clip[0].sel,
          "clipboard: the first at 0 with its hold and its own field, deselected");
    CHECK(clip.size() == 3 && near(clip[1].ms, 250.0) && clip[1].lane == B && near(clip[2].ms, 500.0) && clip[2].tag == 3, "clipboard: the rest relative");

    // a paste at 4000: lands at 4000 / 4250 / 4500; the A note already at 4000.5 is replaced, the B at 4252 (2 ms off) and the X at
    // 4500 on another lane... (X is the clipboard's lane: the X at 4500.0 is replaced); everything else kept and deselected
    std::vector<N> chart = { { 1000.0, A, true, 0.0, 0 }, { 4000.5, A, false, 0.0, 0 }, { 4252.0, B, false, 0.0, 0 }, { 4500.0, X, false, 250.0, 0 },
                             { 4500.0, A, false, 0.0, 0 } };
    rhedit::PasteResult r = rhedit::paste(chart, clip, 4000.0, 60.0, 250.0);
    CHECK(r.pasted == 3 && r.replaced == 2 && r.dropped == 0 && r.merged == 0, "paste: 3 placed, 2 replaced");
    CHECK(chart.size() == 6, "paste: 5 + 3 - 2 notes");
    const N *pa = find(chart, 4000.0, A), *pb = find(chart, 4250.0, B), *px = find(chart, 4500.0, X);
    CHECK(pa && pa->sel && near(pa->hold, 400.0) && pa->tag == 1, "paste: the A at 4000 with its hold, selected");
    CHECK(pb && pb->sel && px && px->sel && near(px->hold, 0.0) && px->tag == 3, "paste: B and X selected; X replaced the old hold (its own hold, a tap)");
    CHECK(find(chart, 4252.0, B) && !find(chart, 4252.0, B)->sel, "paste: a same-lane note 2 ms away kept (not the same note)");
    CHECK(find(chart, 4500.0, A) && !find(chart, 1000.0, A)->sel, "paste: other lanes kept, the old selection cleared");
    CHECK(!find(chart, 4000.5, A), "paste: the A within 1 ms replaced, not doubled");
    bool sorted = true;
    for (size_t i = 1; i < chart.size(); i++) sorted = sorted && chart[i - 1].ms <= chart[i].ms;
    CHECK(sorted, "paste: the chart sorted");
    // the same paste again at the same place: everything replaced by itself, nothing doubled
    r = rhedit::paste(chart, clip, 4000.0, 60.0, 250.0);
    CHECK(r.pasted == 3 && r.replaced == 3 && chart.size() == 6, "paste twice at one place: replaced, not doubled");

    // the D-pad padding on a paste: a pasted D-pad 30 ms after a chart one merges into it (its hold carried); one 30 ms before takes the
    // chart's into itself
    std::vector<N> dclip = { { 0.0, DP, false, 0.0, 7 } };
    std::vector<N> dchart = { { 5000.0, DP, false, 0.0, 0 } };
    r = rhedit::paste(dchart, dclip, 5030.0, 60.0, 250.0);
    CHECK(r.pasted == 1 && r.merged == 1 && dchart.size() == 1 && near(dchart[0].ms, 5000.0), "D-pad: a paste 30 ms after a D-pad note merges into it");
    dchart = { { 5000.0, DP, false, 0.0, 0 } };
    r = rhedit::paste(dchart, dclip, 4970.0, 60.0, 250.0);
    CHECK(r.merged == 1 && dchart.size() == 1 && near(dchart[0].ms, 4970.0) && dchart[0].sel && dchart[0].tag == 7, "D-pad: a paste 30 ms before keeps the pasted one");
    dchart = { { 5000.0, DP, false, 0.0, 0 } };
    std::vector<N> dhold = { { 0.0, DP, false, 400.0, 7 } };
    r = rhedit::paste(dchart, dhold, 4970.0, 60.0, 250.0);
    CHECK(dchart.size() == 1 && near(dchart[0].hold, 400.0), "D-pad: the kept note keeps its hold");
    dchart = { { 5000.0, DP, false, 0.0, 0 } };
    r = rhedit::paste(dchart, dclip, 5100.0, 60.0, 250.0);
    CHECK(r.merged == 0 && dchart.size() == 2, "D-pad: 100 ms apart (past the 60 ms padding) both kept");
    dchart = { { 5000.0, A, false, 0.0, 0 } };
    r = rhedit::paste(dchart, dclip, 5030.0, 60.0, 250.0);
    CHECK(r.merged == 0 && dchart.size() == 2, "D-pad: other lanes are never merged");

    // a stick hold (a gapless one, linked to its take's next flick: `tag` stands for the studio's `linked`) pasted without its next note:
    // its length kept as copied, whatever chart note now follows it on its lane
    const int ST = lane("STICK");
    std::vector<N> sclip = rhedit::clip_from(std::vector<N>{ { 2000.0, ST, true, 300.0, 1 } });
    std::vector<N> schart = { { 6100.0, ST, false, 0.0, 0 } };
    r = rhedit::paste(schart, sclip, 6000.0, 60.0, 250.0);
    const N *sh = find(schart, 6000.0, ST);
    CHECK(r.pasted == 1 && schart.size() == 2 && sh && near(sh->hold, 300.0) && sh->tag == 1, "stick hold: pasted with its length and its link flag");

    // notes landing before the song's start are left out
    std::vector<N> ch2;
    r = rhedit::paste(ch2, clip, -300.0, 60.0, 250.0);
    CHECK(r.pasted == 1 && r.dropped == 2, "paste at -300: the two notes before 0:00 left out");
    CHECK(ch2.size() == 1 && near(ch2[0].ms, 200.0) && ch2[0].lane == X, "paste at -300: the X at 200 placed");

    // --- the collapsed state file
    rhedit::TakesState st, back;
    std::string err;
    st.collapsed = { 2, 5, 7 }, st.open = true;
    CHECK(rhedit::takes_state_parse(rhedit::takes_state_text(st), &back, &err) && back.collapsed == st.collapsed && back.open, "state: text round trip");
    CHECK(rhedit::takes_state_parse("", &back, &err) && back.collapsed.empty() && !back.open, "state: empty text, nothing collapsed");
    const char *hand = "# hand-edited\r\nformat = 1\r\nsomething_else = \"x\"\r\ncollapsed = [ 9,\r\n  3, 3 , # a comment\r\n  12 ]\r\ncollapsed_open = false\r\n[later]\r\ncollapsed = [1]\r\n";
    CHECK(rhedit::takes_state_parse(hand, &back, &err) && back.collapsed == std::vector<int>({ 3, 9, 12 }) && !back.open,
          "state: CRLF, comments, a list over lines, a repeat, unknown keys and tables read past");
    const struct { const char *t, *what; } bad[] = {
        { "format = 2\n", "a newer format" },
        { "collapsed_open = yes\n", "a bool that isn't one" },
        { "collapsed = [1, 2\n", "an unclosed list" },
        { "collapsed = [1, x]\n", "a take number that isn't one" },
        { "collapsed = 3\n", "a list that isn't one" },
        { "just words\n", "not key = value" },
    };
    for (const auto &b : bad) {
        char m[200];
        err.clear();
        const bool ok = rhedit::takes_state_parse(b.t, &back, &err);
        snprintf(m, sizeof m, "state refused: %s (%s)", b.what, err.c_str());
        CHECK(!ok && err.compare(0, 5, "line ") == 0, m);
    }
    // a take shifted by the calibrated latency (PB-RH-CALIB): hits, holds and the lead-in's negative times move, latency_ms follows, the
    // file says so, a snapshot restores it (the takes screen's undo)
    {
        RhTake t{};
        t.id = 7, t.speed = 0.8F, t.latency_ms = 0.0F;
        rh_take_add_hold(&t, -2000.0, (u8)A, 66.7);
        rh_take_add_hold(&t, -100.0, (u8)X, 250.0);
        rh_take_add_hold(&t, 500.0, (u8)B, 0.0);
        rh_take_add_hold(&t, 1234.5, (u8)DP, 400.0);
        const rhedit::TakeSnap before = rhedit::take_snap(t);
        const double d = rhedit::latency_shift_ms(t.latency_ms, t.speed, 50.0F);
        CHECK(near(d, -40.0), "take shift: recorded at latency 0, 0.8x, the output lags 50 ms: 40 song ms earlier");
        CHECK(near(rhedit::latency_shift_ms(20.0F, 1.0F, 50.0F), -30.0) && near(rhedit::latency_shift_ms(50.0F, 1.0F, 20.0F), 30.0),
              "take shift: 1x from 20 to 50 ms is 30 earlier; from 50 to 20, 30 later");
        rhedit::take_shift(&t, d);
        const bool moved = t.n == 4 && near(t.note[0].ms, -2040.0) && near(t.note[0].hold_ms, 66.7) && near(t.note[1].ms, -140.0) &&
                           near(t.note[1].hold_ms, 250.0) && near(t.note[2].ms, 460.0) && near(t.note[2].hold_ms, 0.0) && near(t.note[3].ms, 1194.5) &&
                           near(t.note[3].hold_ms, 400.0) && t.note[3].lane == DP;
        CHECK(moved, "take shift: every hit 40 ms earlier, the lead-in's negative ones too; holds keep their length (the releases move with them)");
        CHECK(fabs(t.latency_ms - 50.0F) < 1e-4F, "take shift: latency_ms now 50 (so re-timing to 50 again moves nothing)");
        CHECK(near(rhedit::latency_shift_ms(t.latency_ms, t.speed, 50.0F), 0.0), "take shift: applied once only");
        char *txt = rh_take_text(&t);
        RhTake back{};
        char e2[200];
        const bool parsed = txt && rh_take_parse(&back, txt, e2, sizeof e2) == 0;
        CHECK(parsed && strstr(txt, "latency_ms = 50.0") && strstr(txt, "\"-2040.0 A 66.7\"") && back.n == 4 && fabs(back.note[1].ms + 140.0) < 0.06,
              "take shift: the file writes latency_ms = 50.0 and the moved hits (\"-2040.0 A 66.7\"), and reads back");
        free(txt), rh_take_free(&back);
        rhedit::take_shift(&t, 12.5);   // (by a typed amount: latency_ms follows at the take's speed)
        CHECK(fabs(t.latency_ms - (50.0F - 12.5F / 0.8F)) < 1e-4F && near(t.note[2].ms, 472.5), "take shift: +12.5 ms (later) at 0.8x: latency_ms 50 - 15.6");
        CHECK(rhedit::take_restore(&t, before) && t.n == 4 && near(t.note[0].ms, -2000.0) && near(t.note[3].ms, 1234.5) && t.latency_ms == 0.0F,
              "take shift: the snapshot restores the hits and latency_ms (undo)");
        rhedit::TakeSnap other = before;
        other.id = 8;
        CHECK(!rhedit::take_restore(&t, other), "take shift: another take's snapshot is refused");
        rhedit::TakeSnap more = before;
        for (int i = 0; i < 600; i++) more.notes.push_back(RhTakeNote{ 5000.0 + i, (u8)A, 0.0 });
        CHECK(rhedit::take_restore(&t, more) && t.n == 604 && near(t.note[603].ms, 5599.0), "take shift: a snapshot with more notes than the take has room for");
        rh_take_free(&t);
    }

    char dir[] = "/tmp/rhstudio_edit_XXXXXX";
    CHECK(mkdtemp(dir) != nullptr, "a temp folder");
    const std::string path = std::string(dir) + "/state.toml";
    CHECK(rhedit::takes_state_load(path, &back, &err) && back.collapsed.empty(), "state: a missing file is nothing collapsed");
    CHECK(rhedit::takes_state_save(st, path, &err) && exists(path.c_str()) && !exists((path + ".tmp").c_str()), "state: saved (no .tmp left)");
    CHECK(rhedit::takes_state_load(path, &back, &err) && back.collapsed == st.collapsed && back.open, "state: loaded back");
    st.collapsed.clear(), st.open = true;
    CHECK(rhedit::takes_state_save(st, path, &err) && exists(path.c_str()), "state: the group open with nothing in it is still written");
    st.open = false;
    CHECK(rhedit::takes_state_save(st, path, &err) && !exists(path.c_str()), "state: nothing collapsed and closed removes the file");
    FILE *f = fopen(path.c_str(), "w");
    if (f) fputs("format = 1\ncollapsed = [1,\n", f), fclose(f);
    CHECK(!rhedit::takes_state_load(path, &back, &err) && err.find("state.toml") != std::string::npos, "state: a broken file is an error naming it");
    remove(path.c_str()), rmdir(dir);

    printf(fails ? "%d FAILED\n" : "all ok\n", fails);
    return fails ? 1 : 0;
}
