// rhstudio.cpp — the rhythm studio: see rhstudio.h.
extern "C" {
#include "au_clip.h"
#include "au_mix.h"
#include "rhstudio.h"
#include "rhythm_beats.h"
#include "rhythm_chart.h"
#include "rhythm_sections.h"
#include "rhythm_take.h"
extern "C" {
#include "input.h"   // (the pad's timing source: input_stamp_period_ms)
}
#include "rhythmfight_game.h"
#include "au_wav.h"
#include "mesh.h"
#include "rhythm_wave.h"
#include "themepack.h"
}

#ifdef SM_IMGUI
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <dirent.h>
#include <time.h>

#include <algorithm>
#include <atomic>
#include <string>
#include <thread>
#include <vector>

#include "imgui.h"
#include "rhstudio_edit.h"

namespace {

const char *const kFightModes[RF_SND_COUNT] = { "blob", "gate", "all", "burst" };   // (RF_SND_*: the fight's hit sound, its combo and studio.toml)

struct SongItem {
    std::string key;      // "song:<id>" or "<theme folder>/<file>"
    std::string title, artist, path, origin;
    bool chart = false;   // a chart file exists
};

struct ClickBuf {
    std::vector<s16> pcm;
    AuPcm au{};
};

typedef std::vector<double> Beats;   // ms, in order

// The takes screen: a note of the chart or the combine's proposal (song ms, TtLane; hold: a hold note's length in song ms, 0 a tap), and a
// recorded take with its selection. A proposal's note keeps how long each agreeing take held it (votes: rh_hold_decide), so the hold
// threshold can decide it again.
struct ENote {
    double ms;
    int lane;
    bool sel;
    double hold = 0.0;
    std::vector<float> votes;
    bool linked = false;   // a stick hold that ends on the next note of its lane (gapless: its take ended it at the next hit; rh_notes_link)
};
// A pad the record mode reads (every connected gamepad: each its own detector, so two pads' stick motions never mix).
constexpr int kRecPads = 8;
struct RecPad {
    bool on = false;                   // connected this frame
    std::string name, tag;
    RhDetect det{};
    bool stream = false;               // its detector is on time-stamped changes (RhDetect.changes), not frame polls
    u64 prime_ns = 0;                  // (stream: the poll that primed it; the samples at or before it are in it)
    u64 ns = 0;                        // its last poll
    PadFrame prev{};
    const char *timing = "frame", *label = "frame poll";   // its timing source (input_timing_key) and the bar's label
};

// The takes screen's SECTION NOTES (rhythm_sections.h): free text on a span of the song (song ms; a == b: a point), the charter's own
// annotations, saved beside the takes (<chart>.takes/notes.toml), never in the chart.
struct Sect {
    double a, b;
    std::string text;
};
// The takes screen's undo: the chart's notes and the section notes together (an edit of either is one step), and the takes a shift moved
// (their notes and latency before it; a step without a shift has none).
struct NSnap {
    std::vector<ENote> cn;
    std::vector<Sect> secs;
    std::vector<rhedit::TakeSnap> takes;
    std::vector<RhContest> areas;   // (the chart's contest areas: an edit of them is a step too)
};

struct TakeRow {
    RhTake t{};
    std::vector<char> sel;     // a note each
    bool use = true;           // one of the takes Combine reads
    bool collapsed = false;    // folded into the "Collapsed" group (<chart>.takes/state.toml)
    std::string file;
};

struct Studio {
    bool open = false;
    RhStudioEnv env{};
    std::string user_dir;
    std::vector<SongItem> songs;
    int cur = -1, want = -1;   // the song shown; one asked for while there are unsaved edits
    bool want_quit = false;    // the window's close (or the app's quit) asked for while there are unsaved edits
    bool quit_ok = false;      // the player answered: the next quit goes through
    char filter[64] = "";
    int screen = 0;
    // the song
    s16 *pcm = nullptr;
    u32 frames = 0, rate = 0, ch = 0;
    double song_ms = 0.0;
    std::vector<float> lo, hi, bass;   // a millisecond each: the waveform's min / max, the bass's peak
    float peak = 1.0F;                 // the waveform's (it's drawn to fill its height)
    RhOnsets ons{};
    // the waveform's VIEW (rhythm_wave.h; Beats and Takes; studio.toml wave_view): 0 classic, 1 bands (low / mid / high lanes), 2 the
    // spectrogram (made on worker threads: SpecJob); each band's attacks over bands and spectrogram (wave_attacks)
    int wave_view = 0;
    bool wave_attacks = true;
    RhBands bands{};
    // SCRUBBING (studio.toml scrub): dragging the paused playhead (or the ruler) snaps it to a step that follows the zoom and plays a grain
    // of the song there each time the snapped place changes; , and . step it. The grains' buffers rotate (a voice reads its own till it ends)
    bool scrub = true;
    double scrub_last = NAN;           // the place the last grain played (NAN: none since the drag began)
    double scrub_px_ms = 0.2;          // the shown timeline's pixels a ms (the step's zoom)
    bool ph_drag = false;              // the Beats screen's playhead held
    ClickBuf grain[8];
    int grain_slot = 0;
    int grain_frame = -1;              // (one grain a frame at most: a slot is reused 8 frames on, its voice long done)
    // the chart
    std::string chart_path, text;
    RhChart *chart = nullptr;
    bool dirty = false;
    Beats beats;
    std::vector<float> off;            // each tap's distance to the song's nearest note attack (ms, + late; NAN: no clear attack within 50 ms)
    std::vector<Beats> undo, redo;
    // transport
    bool playing = false;
    double pause_ms = 0.0;
    RhClock clock{};                   // the song's position against SDL's clock (rhythm_take.h): playing, an instant's song time
    float speed = 1.0F;
    float latency_ms = 0.0F;           // the latency field (--audio-offset-ms, else studio.toml's latency_ms; set by hand or by Calibrate...)
    float lat_file = 0.0F;             // ... as studio.toml keeps it (written with the other settings; a command line's value isn't, unless edited)
    bool lat_in_file = false;
    // taps
    Beats take;
    bool snap = true;
    // view
    double view0 = 0.0, span = 8000.0;
    bool follow = true, show_bass = false;
    float ghost_x = -1.0F;             // paused, the mouse over the timeline: where a click would add a tap
    int drag = -1, sel = -1;
    bool dragged = false;
    Beats drag_from;
    bool click = true;
    bool note_click = true;            // the takes screen: a tap sound on every chart note while the song plays (studio.toml note_clicks)
    ClickBuf clk[2];
    int clk_slot = 0;
    std::string msg;
    bool msg_err = false;
    int open_tab = -1;                 // a tab to select once ($SM_RHS_SCREEN)
    // the takes screen's fight preview (the app's local match drawn into this rect, window coordinates: the window is clear there)
    float pv_rect[4] = { 0, 0, 0, 0 };
    // the chart file, watched: edited elsewhere (and nothing unsaved here), it is read again
    time_t chart_mtime = 0;
    double next_poll = 0.0;
    // the takes screen: the chart's notes (all but [[note]] tables', which are shown, not edited), the combine's proposal, the takes
    std::vector<ENote> cn, pn;
    std::vector<RhNoteDef> tn;
    std::vector<NSnap> nundo, nredo;
    bool notes_dirty = false;
    // the section notes (Sect): their own row over the takes; saved with the takes and by Save, apart from the chart's dirty state
    std::vector<Sect> secs;
    bool secs_dirty = false;
    bool secs_bad = false;             // notes.toml didn't parse: never overwritten (fix it or delete it)
    // the chart's contest areas (rhythm_chart.h RhContest; research/ui/rhythm_fight.md §15): their own row under the section notes, saved
    // with the chart; the mouse on the row: the area, how (0 moved, 1 its start, 2 its end, 3 its finalize point, 4 its blow, 5 a new one)
    std::vector<RhContest> areas;
    bool areas_dirty = false;
    int ar_sel = -1, ar_drag = -1, ar_mode = -1, ar_menu = -1;
    double ar_ms0 = 0.0;
    float ar_x0 = 0.0F;
    bool ar_moved = false;
    RhContest ar_cur{};
    int sec_sel = -1;                  // the selected note
    int sec_drag = -1, sec_mode = -1;  // the mouse on the row: the note (-1: one being drawn), how: 0 moved, 1 its start, 2 its end, 3 drawn; -1 none
    double sec_ms0 = 0.0, sec_a = 0.0, sec_b = 0.0;   // the press (song ms) and the span so far
    float sec_x0 = 0.0F;
    bool sec_moved = false;
    int sec_edit = -1;                 // the note in the editor (-2: a new one); the editor opened once by sec_edit_open
    bool sec_edit_open = false;
    double sec_ea = 0.0, sec_eb = 0.0; // the editor's span (seconds)
    std::vector<char> sec_buf;         // the editor's text
    int sec_menu = -1;                 // the note the right-click menu is for
    double sec_play_a = 0.0, sec_play_end = -1.0;   // a note's span playing: at its end, paused back at its start
    // the takes screen's PREVIEW: the chart's notes played as a rhythm level, judged by the rhythm mode's judge (RhPlay) on every pad
    bool lv_on = false, lv_report = false, lv_ended = false, lv_from_playhead = false;
    bool lv_running = false;           // (playing: the song's stop or the chart's end brings the report up)
    float lv_speed = 1.0F, lv_prev_speed = 1.0F;
    RhChart *lv_chart = nullptr;       // the chart as played: its beat map, the notes (from where it started), no scenes or whiffs
    RhPlay *lv_play = nullptr;
    double lv_from = 0.0;              // the song ms it started from
    int lv_advanced = -1;              // the last song tick the judge advanced to
    double lv_live_from = RH_MS_NONE, lv_live_at = 0.0;   // (dev, $SM_RHS_LV_LIVE: a live preview from there, once the app has run lv_live_at ms)
    // the PREVIEW's fight (research/ui/rhythm_fight.md §10, §16): two fighters of one game the fight plays on the app's local match, the rhythm fight's conductor landing a
    // contact on every note (close notes merged into one target). Its settings last for the session (nothing is written to the content folder).
    bool fight = false;                // the option: the preview runs the fight
    bool fight_click = false;          // a click on every target
    int fight_gap = RF_MERGE_GAP;      // the merge gap (ticks)
    std::string fight_id[2] = { "fox", "marth" };
    std::vector<std::pair<std::string, std::string>> fight_roster;   // the runnable fighters of the games the fight plays: id ("fox", "ssb64:mario"), label
    bool fight_on = false;             // its match exists (started; maybe loading)
    std::string fight_running[2];      // ... with these fighters
    bool fight_wait = false;           // the preview's song waits for the match (loading, the countdown, the conductor's tables)
    bool fight_armed = false;          // the notes are its targets and the song is its clock
    std::string fight_err;
    double dev_fight_at = RH_MS_NONE;  // ($SM_RHS_LV with $SM_RHS_FIGHT: an offline run's song ms the match is stepped to)
    // its SOUND GATE (rhstudio.h fight_gate; research/ui/rhythm_fight.md "Sound gate"): only the game sounds starting around a target at full
    // level (studio.toml fight_sound_gate, fight_gate_before_ms, fight_gate_after_ms, fight_gate_outside_db)
    bool gate = true;
    bool fight_snap = false;           // "snap hits to notes" (studio.toml fight_snap_hits; research/ui/rhythm_fight.md §12)
    int fight_mode = RF_SND_BLOB;      // "hit sound": RF_SND_* (studio.toml fight_hit_sound; research/ui/rhythm_fight.md §13); the gate is its RF_SND_GATE
    float gate_pre = RHS_GATE_PRE_MS, gate_post = RHS_GATE_POST_MS, gate_out = RHS_GATE_OUT_DB;
    std::vector<TakeRow> takes;
    // recording: the take being made, every connected pad with its own hit detector (rhythm_take.h), merged into the one take
    bool rec = false;
    RhTake rec_take{};
    float rec_speed = 0.8F;
    RhStickCfg stick{};
    RecPad pads[kRecPads];             // by gamepad slot (the dev script's pad: slot 0)
    int npads = 0;                     // connected this frame
    u64 frame_prev_ns = 0;             // (the frame poll's period, for the bar)
    double frame_ms = 16.7;
    int pad_hits = 0;                  // (the hits seen on the pads since the screen opened: "is it reading my pad?")
    int last_hit_lane = -1;
    std::string last_hit_tag;          // (which pad made it: "port 2")
    u64 last_hit_ns = 0;
    // combine
    int comb_n = 2, comb_div = 0;
    float comb_w = 40.0F;
    float lead_ms = (float)RH_LEAD_MS;       // the lead-in (rhythm_take.h): a start from the song's beginning on the takes screen begins this far before 0; studio.toml
    bool click_pend = false;                 // the click track waits for the song's 0 (a start in the lead-in)
    float hold_min = (float)RH_HOLD_MIN_MS;   // the hold threshold (rhythm_take.h): a take hit held this long becomes a hold note; studio.toml
    int hdrag = -1;                    // a chart hold's end dragged (its note), its length so far
    double hdrag_len = 0.0;
    // the rows' mouse: a box selection, a drag of the selected chart / proposal notes
    bool box = false, ndrag = false;
    ImVec2 box0{};
    double ndrag_ms0 = 0.0, ndrag_d = 0.0;
    float rows_scroll = 0.0F;          // the takes' area scrolled (the chart, proposal and recording rows stay pinned above it)
    bool stick_open = false;
    // copy / paste of notes into the chart (rhstudio_edit.h): the clipboard (times relative to its first note, which was at clip_ms0), and
    // paste mode: a ghost of the clipboard with its first note at paste_at (the mouse over the timeline, else the playhead; on the grid)
    std::vector<ENote> clip;
    double clip_ms0 = 0.0;
    bool paste_mode = false;
    double paste_at = 0.0, paste_t = -10.0;   // (paste_t: when the last paste landed, so the click's double-click adds nothing)
    double dev_paste_at = -1.0;        // ($SM_RHS_PASTE_GHOST: the ghost's place without a mouse)
    float paste_off = 4.0F;            // "Paste at offset...": the offset typed, in beats or ms
    int paste_unit = 0;                // 0 beats, 1 ms
    // the takes' "Collapsed" group shown expanded; state.toml didn't parse (never overwritten)
    bool coll_open = false, tstate_bad = false;
    // the latency CALIBRATION (rhythm_take.h "latency calibration"): a metronome as the song, the player's taps on its clicks against them
    struct Cal {
        bool open = false, running = false, focus = false;
        float bpm = 100.0F;            // (100: 600 ms a beat, so a tap still matches its click 300 ms late, the field's top)
        int want = 24;                 // good taps that finish it
        RhCalib c{};
        RhClock clock{};               // the metronome song's heard clock (as the transport's, for its own song)
        std::vector<s16> pcm;
        u64 last_tap_ns = 0;           // (the panel flashes a tap)
        double last_off = 0.0;
        bool last_kept = false;
        std::string end;               // why it stopped ("" while running or before a run)
    } cal;
    // "Shift takes...": the takes a shift moves (their numbers), to a latency (each by -(L - its latency) x its speed) or by ms
    bool shift_req = false;            // the dialog opens next frame
    std::vector<int> shift_ids;        // the selected takes when it opened
    int shift_scope = 0;               // 0 those, 1 every take of the chart
    int shift_mode = 0;                // 0 to latency shift_lat, 1 by shift_ms
    float shift_lat = 0.0F, shift_ms = 0.0F;
};

Studio S;

// (the latency calibration and the takes' shift: defined with the studio's settings, used from the toolbars, the pads and the keys)
void cal_tap(u64 ns);
void cal_frame();
void cal_stop(const char *why);
void cal_start();
void cal_window();
void latency_field(const char *tip);
TakeRow *take_by_id(int id);
bool take_write(const TakeRow &r);
void shift_open(int only_id = -1);
void shift_dialog();

void say(const std::string &m, bool err = false)
{
    S.msg = m, S.msg_err = err;
    if (SDL_getenv("SM_RHS_LOG")) fprintf(stderr, "rhythm studio: %s\n", m.c_str());   // (dev: the bar's messages to the log too)
}

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)tolower(c); });
    return s;
}

std::string slug(const std::string &key)
{
    std::string o;
    for (char c : key) o += isalnum((unsigned char)c) || c == '-' || c == '_' ? c : '_';
    return o;
}

std::string chart_path_of(const std::string &key) { return S.user_dir + "/rhythm/" + slug(key) + ".toml"; }

bool exists(const std::string &p)
{
    struct stat st;
    return stat(p.c_str(), &st) == 0;
}

time_t file_mtime(const std::string &p)
{
    struct stat st;
    return stat(p.c_str(), &st) == 0 ? st.st_mtime : 0;
}

bool read_text(const std::string &p, std::string &out)
{
    FILE *f = fopen(p.c_str(), "rb");
    if (!f) return false;
    out.clear();
    char buf[65536];
    for (size_t n; (n = fread(buf, 1, sizeof buf, f)) > 0;) out.append(buf, n);
    fclose(f);
    return true;
}

bool write_text(const std::string &p, const std::string &t)
{
    const std::string tmp = p + ".tmp";
    FILE *f = fopen(tmp.c_str(), "wb");
    if (!f) return false;
    const bool ok = fwrite(t.data(), 1, t.size(), f) == t.size();
    fclose(f);
    return ok && rename(tmp.c_str(), p.c_str()) == 0;
}

// --- the songs -------------------------------------------------------------------------------------------------------

void list_songs()
{
    S.songs.clear();
    std::vector<std::string> seen;
    auto add = [&](SongItem it) {
        if (it.path.empty() || !exists(it.path) || std::find(seen.begin(), seen.end(), it.path) != seen.end()) return;
        seen.push_back(it.path);
        it.chart = exists(chart_path_of(it.key));
        S.songs.push_back(it);
    };
    if (const SongLib *lib = S.env.songs)
        for (int i = 0; i < lib->nsongs; i++) {
            const SongLibSong *so = &lib->songs[i];
            SongItem it;
            it.key = std::string("song:") + so->id;
            it.title = so->title[0] ? so->title : so->id;
            it.artist = so->artist;
            it.path = std::string(lib->dir) + "/" + so->file;
            it.origin = "library";
            add(it);
        }
    if (const ThemeLib *tl = S.env.themes)
        for (int t = 0; t < tl->n; t++) {
            const Theme *th = tl->t[t];
            for (int f = 0; f < th->def.nfiles; f++) {
                const char *fn = th->def.files[f];
                const bool lib = !strncmp(fn, "song:", 5);
                if (!lib && theme_file_kind(fn) != THEME_FILE_AUDIO) continue;
                char path[1024];
                if (!theme_file_path(th, f, path, sizeof path)) continue;
                SongItem it;
                it.key = lib ? std::string(fn) : std::string(th->folder) + "/" + fn;
                const ThemeSong *ts = theme_song(&th->def, f);
                char label[128];
                theme_file_label(fn, label, sizeof label);
                it.title = ts && ts->title[0] ? ts->title : label;
                it.artist = ts ? ts->artist : "";
                it.path = path;
                it.origin = th->def.name;
                add(it);
            }
            // the theme's sound pack's own tracks (themepack.h [music]: the cinematic's and the victory screen's), for charting beats to time
            // those scenes' animations against
            std::string ptext;
            if (th->def.sound_pack[0] && read_text(std::string(th->dir) + "/" + th->def.sound_pack, ptext)) {
                ThemePack *pk = (ThemePack *)calloc(1, sizeof *pk);
                char err[160];
                if (pk && !themepack_parse(pk, ptext.c_str(), err, sizeof err)) {
                    const char *const rel[2] = { pk->music_cinematic, pk->music_victory };
                    const char *const what[2] = { "cinematic", "victory" };
                    for (int k = 0; k < 2; k++) {
                        if (!rel[k][0]) continue;
                        SongItem it;
                        it.key = std::string(th->folder) + "/" + rel[k];
                        char label[128];
                        theme_file_label(rel[k], label, sizeof label);
                        it.title = std::string(label) + " (" + what[k] + ")";
                        it.path = std::string(th->dir) + "/" + rel[k];
                        it.origin = th->def.name;
                        add(it);
                    }
                }
                free(pk);
            }
        }
    std::sort(S.songs.begin(), S.songs.end(), [](const SongItem &a, const SongItem &b) {
        if (a.chart != b.chart) return a.chart;   // (the songs with charts first)
        return lower(a.title) < lower(b.title);
    });
}

void stop_audio()
{
    if (S.env.audio) app_audio_rhythm_song(S.env.audio, nullptr, 0, 0, 0, 0.0, 1.0F);   // (cancels the song and the click at once)
    S.playing = false, S.click_pend = false;
}

void spec_start();

void analyse()
{
    S.song_ms = S.rate ? S.frames * 1000.0 / S.rate : 0.0;
    const size_t n = (size_t)((u64)S.frames * 1000 / std::max<u32>(1, S.rate)) + 1;   // (a bin a ms by each sample's own time: no drift at 44.1 kHz)
    S.lo.assign(n, 0.0F), S.hi.assign(n, 0.0F), S.bass.assign(n, 0.0F);
    const double a = 1.0 - exp(-2.0 * M_PI * 150.0 / std::max<u32>(1, S.rate));
    double lp = 0.0;
    for (u32 i = 0; i < S.frames; i++) {
        float m = 0.0F;
        for (u32 c = 0; c < S.ch; c++) m += S.pcm[(size_t)i * S.ch + c];
        m /= 32768.0F * (float)S.ch;
        lp += a * (m - lp);
        const size_t k = (size_t)((u64)i * 1000 / S.rate);
        S.lo[k] = std::min(S.lo[k], m), S.hi[k] = std::max(S.hi[k], m);
        S.bass[k] = std::max(S.bass[k], (float)fabs(lp));
    }
    S.peak = 1e-3F;
    for (size_t k = 0; k < n; k++) S.peak = std::max(S.peak, std::max(S.hi[k], -S.lo[k]));
    rh_onsets_free(&S.ons);
    rh_onsets(S.pcm, S.frames, S.ch, S.rate, &S.ons);
    const u64 t0 = SDL_GetTicksNS();
    rh_bands_free(&S.bands);
    rh_bands(S.pcm, S.frames, S.ch, S.rate, &S.bands);
    fprintf(stderr, "rhythm studio: bands %d ms, %d attacks (%.0f ms)\n", S.bands.n, S.bands.natt, (double)(SDL_GetTicksNS() - t0) / 1e6);
    if (S.wave_view == 2) spec_start();
}

// --- the waveform views (rhythm_wave.h) -----------------------------------------------------------------------------------------------

// The spectrogram: computed once a song on worker threads (each a range of columns), kept in memory (RhSpec: 128 rows a 2.5 ms column, u8
// dB codes: about 15 MB for a 5-minute song). Its own object, not the Studio's, so its threads are joined at exit too; stop() cancels
// them before the song's samples go.
struct SpecPart {
    int last = 0;   // (its range's columns done, as last told)
};
struct SpecJob {
    RhSpec spec{};
    std::vector<std::thread> th;
    std::vector<SpecPart> parts;
    std::atomic<int> done{ 0 }, left{ 0 };
    std::atomic<bool> cancel{ false };
    bool started = false, ready = false;
    double top_db = -20.0;
    u64 t0 = 0;
    void join()
    {
        for (std::thread &t : th)
            if (t.joinable()) t.join();
        th.clear();
    }
    void stop()
    {
        cancel = true;
        join();
        rh_spec_free(&spec);
        started = ready = false, done = 0, left = 0, cancel = false;
    }
    ~SpecJob()
    {
        cancel = true;
        join();
    }
};
SpecJob SJ;

// The spectrogram's texture for one timeline (0 Beats, 1 Takes): the visible span drawn into W x rows pixels (each pixel column the
// strongest of its columns, or the two either side interpolated when zoomed in), drawn again when the view or the level changes.
struct SpecTex {
    MeshImage *img = nullptr;
    std::vector<u8> px;
    double v0 = NAN, span = 0.0, top = 0.0;
    int w = 0;
};
SpecTex STX[2];
std::vector<double> dev_scrub;   // ($SM_RHS_SCRUB: places still to scrub to, one a frame)
int dev_scrub_tail = 0;          // (frames a capture keeps running after the last)

bool spec_tick(void *user, s32 done)
{
    SpecPart *p = (SpecPart *)user;
    SJ.done += done - p->last, p->last = done;
    return !SJ.cancel.load();
}

void spec_start()
{
    if (SJ.started || !S.pcm || !S.frames) return;
    if (!rh_spec_alloc(S.frames, S.rate, &SJ.spec)) return say("no memory for the spectrogram", true);
    for (SpecTex &t : STX) t.v0 = NAN;
    SJ.started = true, SJ.ready = false, SJ.done = 0, SJ.t0 = SDL_GetTicksNS();
    const unsigned hw = std::thread::hardware_concurrency();
    const int n = (int)std::max(1u, std::min(4u, hw > 1 ? hw - 1 : 1u));
    SJ.parts.assign((size_t)n, SpecPart{});
    SJ.left = n;
    const s16 *pcm = S.pcm;
    const u32 fr = S.frames, ch = S.ch;
    for (int k = 0; k < n; k++) {
        const s32 c0 = (s32)((s64)SJ.spec.cols * k / n), c1 = (s32)((s64)SJ.spec.cols * (k + 1) / n);
        SJ.th.emplace_back([=] {
            rh_spec_columns(&SJ.spec, pcm, fr, ch, c0, c1, spec_tick, &SJ.parts[(size_t)k]);
            SJ.left--;
        });
    }
}

// Once a frame: the workers finished, joined; the view's level found.
void spec_poll()
{
    if (!SJ.started || SJ.ready || SJ.left.load() > 0) return;
    SJ.join();
    SJ.top_db = rh_spec_top_db(&SJ.spec);
    SJ.ready = true;
    fprintf(stderr, "rhythm studio: spectrogram %d x %d (%.1f MB) in %.0f ms on %d threads, top %.1f dB\n", SJ.spec.cols, SJ.spec.rows,
            (double)SJ.spec.cols * SJ.spec.rows / 1048576.0, (double)(SDL_GetTicksNS() - SJ.t0) / 1e6, (int)SJ.parts.size(), SJ.top_db);
}

constexpr ImU32 kBandCol[RH_BANDS] = { IM_COL32(70, 140, 255, 255), IM_COL32(255, 160, 60, 255), IM_COL32(230, 236, 255, 255) };
const char *const kBandName[RH_BANDS] = { "LOW", "MID", "HIGH" };
constexpr double kSpecRange = 60.0;   // the colour map's dB range, under the song's top level

void spec_draw(ImDrawList *dl, int slot, ImVec2 a, ImVec2 b, double v0, double span)
{
    SpecTex &t = STX[slot];
    const RhSpec &sp = SJ.spec;
    const int W = (int)(b.x - a.x), R = sp.rows;
    if (W <= 0 || !sp.db || R > 512) return;
    if (t.v0 != v0 || t.span != span || t.w != W || t.top != SJ.top_db || !t.img) {
        t.px.assign((size_t)W * R * 4, 0);
        u32 lut[256];
        for (int c = 0; c < 256; c++) lut[c] = rh_spec_colour((float)((rh_spec_db((u8)c) - (SJ.top_db - kSpecRange)) / kSpecRange));
        u32 *px = (u32 *)t.px.data();
        u8 best[512];
        for (int x = 0; x < W; x++) {
            const double c0 = (v0 + span * x / W) / sp.hop_ms, c1 = (v0 + span * (x + 1) / W) / sp.hop_ms;
            if (c1 - c0 <= 1.0) {   // zoomed in: the two columns either side of the pixel's middle, interpolated
                const double cf = (c0 + c1) * 0.5;
                const int i = (int)floor(cf);
                if (i < 0 || i + 1 >= sp.cols) continue;
                const double f = cf - i;
                const u8 *p = sp.db + (size_t)i * R, *q = p + R;
                for (int r = 0; r < R; r++) best[r] = (u8)(p[r] + (q[r] - p[r]) * f + 0.5);
            } else {   // zoomed out: the strongest of its columns (two dozen looked at, at most)
                const int i0 = std::max(0, (int)floor(c0)), i1 = std::min(sp.cols, (int)ceil(c1));
                if (i0 >= i1) continue;
                memset(best, 0, (size_t)R);
                for (int i = i0; i < i1; i += std::max(1, (i1 - i0) / 24)) {
                    const u8 *p = sp.db + (size_t)i * R;
                    for (int r = 0; r < R; r++) best[r] = std::max(best[r], p[r]);
                }
            }
            for (int r = 0; r < R; r++) px[(size_t)(R - 1 - r) * W + x] = lut[best[r]];
        }
        t.img = mesh_image_update(t.img, t.px.data(), (u32)W, (u32)R);
        t.v0 = v0, t.span = span, t.w = W, t.top = SJ.top_db;
    }
    if (t.img) dl->AddImage((ImTextureID)mesh_image_native(t.img), a, ImVec2(a.x + W, b.y));
}

// A frequency's height in the spectrogram's [y0, y1] (its log axis).
float spec_y(double hz, float y0, float y1)
{
    const RhSpec &sp = SJ.spec;
    const double f = log(std::max(hz, sp.fmin) / sp.fmin) / log(sp.fmax / sp.fmin);
    return y1 - (float)std::min(1.0, f) * (y1 - y0);
}

// Band b's lane in [y0, y1] (high on top, low at the bottom).
void band_lane(int b, float y0, float y1, float *top, float *bot)
{
    const float lh = (y1 - y0) / RH_BANDS;
    *top = y1 - (b + 1) * lh, *bot = *top + lh;
}

void bands_draw(ImDrawList *dl, float x0, float W, float y0, float y1, double v0, double span)
{
    for (int b = 0; b < RH_BANDS; b++) {
        float top, bot;
        band_lane(b, y0, y1, &top, &bot);
        const float mid = (top + bot) * 0.5F, amp = (bot - top) * 0.47F, g = 0.9F / S.bands.ref[b];
        if (b) dl->AddLine(ImVec2(x0, bot), ImVec2(x0 + W, bot), IM_COL32(255, 255, 255, 22));
        const f32 *e = S.bands.env[b];
        for (int x = 0; x < (int)W; x++) {
            int i0 = (int)floor(v0 + span * x / W), i1 = std::max(i0 + 1, (int)floor(v0 + span * (x + 1) / W));
            if (i1 <= 0 || i0 >= S.bands.n) continue;
            i0 = std::max(0, i0), i1 = std::min(S.bands.n, i1);
            float v = 0.0F;
            for (int i = i0; i < i1; i++) v = std::max(v, e[i]);
            const float h = std::min(1.0F, v * g) * amp;
            if (h < 0.3F) continue;
            const float xx = x0 + x + 0.5F;
            dl->AddLine(ImVec2(xx, mid - h), ImVec2(xx, mid + h + 1.0F), kBandCol[b]);
        }
        if (bot - top >= 15.0F) dl->AddText(ImVec2(x0 + 4.0F, top + 1.0F), (kBandCol[b] & 0x00FFFFFFu) | 0xA0000000u, kBandName[b]);
    }
}

// Each band's attacks (rhythm_wave.h) in the view: a line through its lane (bands) or its frequencies (the spectrogram), a notch on top.
void attacks_draw(ImDrawList *dl, float x0, float W, float y0, float y1, double v0, double span, bool spec)
{
    const RhAttack *a = S.bands.att;
    const int n = S.bands.natt;
    int i = (int)(std::lower_bound(a, a + n, v0, [](const RhAttack &x, double ms) { return x.ms < ms; }) - a);
    for (; i < n && a[i].ms <= v0 + span; i++) {
        const float x = x0 + (float)((a[i].ms - v0) / span * W);
        float top, bot;
        if (spec) {
            static const double kEdge[RH_BANDS + 1] = { 0.0, RH_BAND_LO_HZ, RH_BAND_HI_HZ, 1e9 };
            top = spec_y(kEdge[a[i].band + 1], y0, y1), bot = spec_y(kEdge[a[i].band], y0, y1);
        } else
            band_lane(a[i].band, y0, y1, &top, &bot);
        const ImU32 c = kBandCol[a[i].band];
        dl->AddLine(ImVec2(x, top), ImVec2(x, bot), (c & 0x00FFFFFFu) | (spec ? 0xC0000000u : 0x90000000u), 1.0F);
        dl->AddTriangleFilled(ImVec2(x - 3.5F, top), ImVec2(x + 3.5F, top), ImVec2(x, top + 5.0F), c);
    }
}

// The song's waveform in [x0, x0 + W] x [y0, y1] for the view (v0, span), as the view setting draws it; slot: the Beats (0) or Takes (1)
// timeline's. bass: the classic view's bass overlay.
void wave_draw(ImDrawList *dl, int slot, float x0, float W, float y0, float y1, double v0, double span, bool bass)
{
    S.scrub_px_ms = W / span;
    if (S.wave_view == 2 && SJ.ready) {
        spec_draw(dl, slot, ImVec2(x0, y0), ImVec2(x0 + W, y1), v0, span);
        if (S.wave_attacks) attacks_draw(dl, x0, W, y0, y1, v0, span, true);
        if (y1 - y0 >= 50.0F)
            for (double hz : { 100.0, 1000.0, 10000.0 }) {
                const float y = spec_y(hz, y0, y1);
                dl->AddLine(ImVec2(x0, y), ImVec2(x0 + 6.0F, y), IM_COL32(255, 255, 255, 150));
                dl->AddText(ImVec2(x0 + 8.0F, y - 7.0F), IM_COL32(255, 255, 255, 150), hz >= 10000.0 ? "10k" : hz >= 1000.0 ? "1k" : "100");
            }
        return;
    }
    if (S.wave_view == 1 && S.bands.n) {
        bands_draw(dl, x0, W, y0, y1, v0, span);
        if (S.wave_attacks) attacks_draw(dl, x0, W, y0, y1, v0, span, false);
        return;
    }
    const float mid = (y0 + y1) * 0.5F, amp = (y1 - y0) * 0.49F / S.peak;
    for (int x = 0; x < (int)W; x++) {
        int i0 = (int)(v0 + span * x / W), i1 = std::max(i0 + 1, (int)(v0 + span * (x + 1) / W));
        if (i1 <= 0 || i0 >= (int)S.lo.size()) continue;
        i0 = std::max(0, i0), i1 = std::min((int)S.lo.size(), i1);
        float l = 0.0F, h = 0.0F, b = 0.0F;
        for (int i = i0; i < i1; i++) l = std::min(l, S.lo[i]), h = std::max(h, S.hi[i]), b = std::max(b, S.bass[i]);
        const float xx = x0 + x + 0.5F;
        dl->AddLine(ImVec2(xx, mid - h * amp), ImVec2(xx, mid - l * amp + 1.0F), IM_COL32(95, 110, 150, 255));
        if (bass) dl->AddLine(ImVec2(xx, mid - b * amp), ImVec2(xx, mid + b * amp + 1.0F), IM_COL32(255, 150, 60, 110));
    }
    if (S.wave_view == 2 && SJ.started) {   // (the spectrogram on its way: the classic view meanwhile)
        char m[48];
        snprintf(m, sizeof m, "spectrogram %d%%", SJ.spec.cols ? (int)(100.0 * SJ.done.load() / SJ.spec.cols) : 0);
        dl->AddText(ImVec2(x0 + 6.0F, y0 + 2.0F), IM_COL32(255, 220, 150, 230), m);
    }
}

// --- scrubbing --------------------------------------------------------------------------------------------------------------------

// The playhead's snap step now (ms): one a few pixels wide at the shown zoom; shift: 1 ms; alt or scrub off: none (0).
double scrub_step()
{
    const ImGuiIO &io = ImGui::GetIO();
    if (io.KeyAlt || !S.scrub) return 0.0;   // (scrub off: the drag seeks freely, as before)
    if (io.KeyShift) return 1.0;
    return rh_scrub_step(S.scrub_px_ms, 4.0);
}

// A grain of the song at ms (rhythm_wave.h rh_grain: 45 ms from the playhead, a 3 ms fade-in before it, a 10 ms fade-out), on the song's bus.
void grain_play(double ms)
{
    if (!S.scrub || !S.pcm || !S.env.audio || ms < 0.0 || ms >= S.song_ms) return;
    const int fr = ImGui::GetFrameCount();
    if (fr == S.grain_frame) return;
    S.grain_frame = fr;
    ClickBuf &g = S.grain[S.grain_slot = (S.grain_slot + 1) % 8];
    s16 *p = nullptr;
    u32 ch = 0;
    const u32 n = rh_grain(S.pcm, S.frames, S.ch, S.rate, ms, 45.0, 3.0, 10.0, &p, &ch);
    if (!n) return;
    g.pcm.assign(p, p + (size_t)n * ch);
    free(p);
    g.au = AuPcm{ g.pcm.data(), n, S.rate, (u8)ch, 0, 0 };
    app_audio_rhythm_grain(S.env.audio, &g.au);
}

double t_min();

// The paused playhead dragged (or stepped) to ms: snapped to step (0: free), a grain when its place changed.
void scrub_to(double ms, double step)
{
    S.pause_ms = std::max(t_min(), std::min(S.song_ms, rh_scrub_snap(ms, step)));
    if (!(S.pause_ms == S.scrub_last)) grain_play(S.pause_ms);
    S.scrub_last = S.pause_ms;
}

// , and . (paused): the playhead a step left or right (shift: 1 ms), the grain there; the view follows it.
void scrub_nudge(int dir, bool fine)
{
    if (S.playing || S.rec || !S.pcm) return;
    const double step = fine ? 1.0 : rh_scrub_step(S.scrub_px_ms, 4.0);
    S.scrub_last = NAN;
    scrub_to(rh_scrub_snap(S.pause_ms, step) + dir * step, step);
    if (S.pause_ms < S.view0 || S.pause_ms > S.view0 + S.span) S.view0 = S.pause_ms - S.span * 0.5;
}

// --- the beats --------------------------------------------------------------------------------------------------------

void click_make();
bool click_on();
double interval_at(double ms);

const double kNoteWin = 50.0;   // a tap's note: the strongest attack within this many ms

// Taps follow the song's notes (not a tempo): each is judged by the strongest attack near it.
void beats_changed()
{
    S.off.assign(S.beats.size(), NAN);
    for (size_t i = 0; S.ons.n && i < S.beats.size(); i++) {
        f32 st = 0.0F;
        const double p = rh_onset_peak(&S.ons, S.beats[i], kNoteWin, &st);
        if (st > 1.5F) S.off[i] = (float)(S.beats[i] - p);
    }
    if (click_on()) click_make();
}

void edit(const Beats &nb, const char *what)
{
    S.undo.push_back(S.beats);
    if (S.undo.size() > 300) S.undo.erase(S.undo.begin());
    S.redo.clear();
    S.beats = nb;
    S.dirty = true;
    say(what);
    beats_changed();
}

void undo_redo(bool is_undo)
{
    std::vector<Beats> &from = is_undo ? S.undo : S.redo, &to = is_undo ? S.redo : S.undo;
    if (from.empty()) return;
    to.push_back(S.beats);
    S.beats = from.back();
    from.pop_back();
    S.dirty = true;
    say(is_undo ? "undo" : "redo");
    beats_changed();
}

// The taps' spacing around a time (half a second with too few).
double interval_at(double ms)
{
    const Beats &b = S.beats;
    if (b.size() >= 2) {
        size_t i = (size_t)(std::upper_bound(b.begin(), b.end(), ms) - b.begin());
        i = std::max<size_t>(1, std::min(b.size() - 1, i));
        return b[i] - b[i - 1];
    }
    return 500.0;
}

// A tap's time: with "snap", onto the song's strongest note attack within `win` ms; else as it was.
double snap_tap(double ms, double win = kNoteWin)
{
    if (!S.snap || !S.ons.n) return ms;
    f32 st;
    const double p = rh_onset_peak(&S.ons, ms, win, &st);
    return st > 1.5F ? p : ms;
}

// The playback's taps replace the beats they cover.
void take_commit()
{
    if (S.take.empty()) return;
    Beats t = S.take;
    S.take.clear();
    std::sort(t.begin(), t.end());
    double gap;
    if (t.size() >= 2) {
        std::vector<double> d;
        for (size_t i = 1; i < t.size(); i++) d.push_back(t[i] - t[i - 1]);
        std::nth_element(d.begin(), d.begin() + d.size() / 2, d.end());
        gap = d[d.size() / 2];
    } else
        gap = interval_at(t[0]);
    const double a = t.front() - gap * 0.5, z = t.back() + gap * 0.5;
    Beats o;
    for (double m : S.beats)
        if (m < a || m > z) o.push_back(m);
    for (double m : t)
        if (o.empty() || std::none_of(o.begin(), o.end(), [&](double x) { return fabs(x - m) < 30.0; })) o.push_back(m);
    std::sort(o.begin(), o.end());
    char m[96];
    snprintf(m, sizeof m, "%d taps: the taps %.2f s..%.2f s replaced", (int)t.size(), a / 1000.0, z / 1000.0);
    edit(o, m);
}

// --- the chart file -------------------------------------------------------------------------------------------------

std::string chart_template(const SongItem &s)
{
    std::string title = s.title;
    title.erase(std::remove(title.begin(), title.end(), '"'), title.end());
    return "# A rhythm chart (FRONTEND.md \"The rhythm mode\"). The rhythm studio (--rhythm-studio) writes its [beats]; the rest is yours.\n"
           "format = 2\ntitle = \"" + title + "\"\nsong = \"" + s.key + "\"\n";
}

void notes_from_chart();
bool secs_save();
const char *area_problem(int i, bool *warn);
void areas_from_chart();

// The chart written: its [beats] (with two taps or more) and, when they were edited, its notes (format 2: rh_chart_notes_text). The takes
// screen's section notes, when edited, go to their own file beside the takes (secs_save), never into the chart.
bool save()
{
    if (S.cur < 0) return false;
    const bool secs = S.secs_dirty;
    const bool secs_ok = !secs || secs_save();
    for (int i = 0; S.areas_dirty && i < (int)S.areas.size(); i++) {   // (an area the chart would refuse isn't written)
        bool warn;
        if (const char *e = area_problem(i, &warn)) return say("contest area " + std::to_string(i + 1) + ": " + e, true), false;
    }
    if (S.beats.size() < 2 && !S.notes_dirty && !S.areas_dirty) {
        if (secs) return secs_ok && (say("saved the section notes"), true);   // (nothing of the chart's to save)
        return say("tap twice or more first", true), false;
    }
    if (!secs_ok) return false;
    RhChart *c = (RhChart *)calloc(1, sizeof *c);
    if (!c) return false;
    char err[400];
    if (rh_chart_parse(c, S.text.c_str(), err, sizeof err)) {
        free(c);
        return say(std::string("the chart file doesn't parse: ") + err, true), false;
    }
    std::string text = S.text;
    if (S.beats.size() >= 2) {
        c->bpm = 0.0, c->nbeat = (int)std::min<size_t>(S.beats.size(), RH_BEATS);
        for (int i = 0; i < c->nbeat; i++) c->beat_ms[i] = S.beats[i];
        char *t = rh_chart_beats_text(text.c_str(), c);
        if (!t) return free(c), false;
        text = t;
        free(t);
    }
    free(c);
    if (S.notes_dirty || S.areas_dirty) {   // (areas need the notes at the top: format 2 first, then 4)
        std::vector<RhNoteDef> nd;
        for (const ENote &e : S.cn) {
            RhNoteDef d{};
            d.ms = e.ms, d.lane = (u8)e.lane, d.src = RH_NOTE_TOP, d.whiff = -1, d.hold_ms = rh_lane_holdable(e.lane) ? e.hold : 0.0;
            nd.push_back(d);
        }
        char *t = rh_chart_notes_text(text.c_str(), nd.data(), (s32)nd.size());
        if (!t) return false;
        text = t;
        free(t);
        RhChart *chk = (RhChart *)calloc(1, sizeof *chk);   // (what's written must read back)
        const int rc = chk ? rh_chart_parse(chk, text.c_str(), err, sizeof err) : -1;
        free(chk);
        if (rc) return say(std::string("the notes don't fit the chart: ") + err, true), false;
    }
    if (S.areas_dirty) {
        char *t = rh_chart_contests_text(text.c_str(), S.areas.data(), (s32)S.areas.size());
        if (!t) return false;
        text = t;
        free(t);
        RhChart *chk = (RhChart *)calloc(1, sizeof *chk);
        const int rc = chk ? rh_chart_parse(chk, text.c_str(), err, sizeof err) : -1;
        free(chk);
        if (rc) return say(std::string("the contest areas don't fit the chart: ") + err, true), false;
    }
    mkdir((S.user_dir + "/rhythm").c_str(), 0755);
    if (!write_text(S.chart_path, text)) return say("can't write " + S.chart_path, true), false;
    S.text = text;
    S.dirty = false;
    S.songs[S.cur].chart = true;
    S.chart_mtime = file_mtime(S.chart_path);
    char perr[400];
    rh_chart_parse(S.chart, S.text.c_str(), perr, sizeof perr);
    if (S.notes_dirty) S.notes_dirty = false, notes_from_chart();
    if (S.areas_dirty) areas_from_chart();
    say("saved " + S.chart_path + (secs ? " and the section notes" : ""));
    return true;
}

void remember(const std::string &key)
{
    mkdir((S.user_dir + "/rhythm").c_str(), 0755);
    write_text(S.user_dir + "/rhythm/.studio_song", key);
}

// The chart file read and parsed: its text, scenes, notes and taps. False: no file (a parse error is said, and keeps what was there).
bool read_chart()
{
    std::string t;
    if (!read_text(S.chart_path, t)) return false;
    char err[400];
    S.chart_mtime = file_mtime(S.chart_path);
    if (rh_chart_parse(S.chart, t.c_str(), err, sizeof err)) {
        say(S.chart_path + ": " + err, true);
        return true;
    }
    S.text = t;
    S.beats.clear();
    for (int k = 0; k < S.chart->nbeat; k++) S.beats.push_back(S.chart->beat_ms[k]);
    if (S.chart->bpm > 0.0)   // (a constant tempo: as its beats over the song)
        for (double b = S.chart->beat_offset_ms; b <= S.song_ms; b += 60000.0 / S.chart->bpm) S.beats.push_back(b);
    if (!S.notes_dirty) notes_from_chart();
    if (!S.areas_dirty) areas_from_chart();
    say(S.chart_path);
    return true;
}

// The chart's notes as the takes screen edits them (from S.chart): the [[note]] tables' (whiff spans) apart, shown only.
void notes_from_chart()
{
    S.cn.clear(), S.tn.clear();
    for (int k = 0; k < S.chart->nnote; k++) {
        const RhNoteDef &d = S.chart->note[k];
        if (d.src == RH_NOTE_TABLE) S.tn.push_back(d);
        else S.cn.push_back(ENote{ d.ms, d.lane, false, d.hold_ms, {} });
    }
}

void load_takes();
void takes_state_load();
void secs_load();

void fight_stop();
void fight_roster_load();
std::string fight_label(const std::string &id);

void load_song(int i)
{
    stop_audio();
    SJ.stop();   // (its workers read the samples)
    for (SpecTex &t : STX) t.v0 = NAN;
    free(S.pcm);
    S.pcm = nullptr, S.frames = 0;
    S.scrub_last = NAN, S.ph_drag = false;
    S.cur = i, S.want = -1;
    S.beats.clear(), S.take.clear(), S.undo.clear(), S.redo.clear();
    S.dirty = false, S.sel = -1, S.drag = -1;
    S.pause_ms = 0.0, S.view0 = -200.0;
    S.notes_dirty = false, S.cn.clear(), S.pn.clear(), S.tn.clear(), S.nundo.clear(), S.nredo.clear();
    S.areas.clear(), S.areas_dirty = false, S.ar_sel = S.ar_drag = S.ar_mode = -1;
    S.rec = false, S.box = S.ndrag = false, S.rows_scroll = 0.0F;
    const SongItem &s = S.songs[i];
    // the audio, decoded whole and levelled as the theme player levels it
    std::string bytes;
    if (read_text(s.path, bytes)) {
        S.pcm = au_clip_decode((const u8 *)bytes.data(), bytes.size(), &S.frames, &S.ch, &S.rate);
        if (S.pcm && S.frames) {
            f32 peak = 0.0F;
            const f32 loud = au_clip_loudness(S.pcm, S.frames, S.ch, S.rate, &peak);
            au_clip_apply_gain(S.pcm, (size_t)S.frames * S.ch, au_clip_norm_gain(loud, peak, AU_CLIP_TARGET_DB, AU_CLIP_PEAK_CEILING));
        }
    }
    if (!S.pcm || !S.frames) {
        free(S.pcm);
        S.pcm = nullptr, S.frames = 0;
        S.lo.clear(), S.hi.clear(), S.bass.clear();
        rh_onsets_free(&S.ons);
        rh_bands_free(&S.bands);
        say("can't decode " + s.path, true);
    } else
        analyse();
    // its chart
    S.chart_path = chart_path_of(s.key);
    if (!read_chart()) {
        S.text = chart_template(s);
        memset(S.chart, 0, sizeof *S.chart);
        say(S.pcm ? "no chart yet: play (Space) and tap along (T), or pause and click to add taps" : S.msg, !S.pcm);
    }
    beats_changed();
    load_takes();
    secs_load();
    remember(s.key);
    fprintf(stderr, "rhythm studio: %s (%s): %.1f s, %d taps\n", s.title.c_str(), s.key.c_str(), S.song_ms / 1000.0, (int)S.beats.size());
}

// --- transport -------------------------------------------------------------------------------------------------------

double pos_at(u64 ns)
{
    if (!S.playing) return S.pause_ms;
    return rh_clock_at(&S.clock, ns);
}

double pos_now() { return pos_at(SDL_GetTicksNS()); }

// The earliest song ms the transport goes to: the lead-in's on the takes screen (and its preview: song time runs negative there), else 0.
double t_min()
{
    return S.screen == 2 || S.open_tab == 2 || S.lv_on ? -(double)S.lead_ms : 0.0;
}

// Where a play, a recording or the preview asked to start at `ms` begins: on the takes screen from the song's beginning, the lead-in before
// it (rh_lead_start: from 0 at -lead_ms; a negative playhead as it is); elsewhere as asked.
double start_at(double ms)
{
    return t_min() < 0.0 ? rh_lead_start(ms, (double)S.lead_ms) : ms;
}

// From song ms `ms` (negative: the lead-in; the song's audio scheduled to start when the clock reaches 0, on the output's sample count:
// app_audio_rhythm_song with a negative start; the clock runs from `ms` through 0 without a seam).
void play_from(double ms)
{
    if (!S.pcm || !S.env.audio) return;
    ms = std::max(t_min(), std::min(S.song_ms, ms));
    const bool clk = click_on();
    if (clk) S.playing = false, click_make();   // (the current source: this screen's taps or notes; not started here, below)
    app_audio_rhythm_song(S.env.audio, S.pcm, S.frames, S.rate, S.ch, ms / 1000.0, S.speed);
    S.click_pend = clk && ms < 0.0;   // (the click locks to the song's render position: started once the song has, clock_frame)
    if (clk && ms >= 0.0) app_audio_rhythm_click(S.env.audio, &S.clk[S.clk_slot].au, ms / 1000.0);
    else if (!clk) app_audio_rhythm_click(S.env.audio, nullptr, 0.0);   // (no click left from another screen or setting)
    S.playing = true;
    rh_clock_start(&S.clock, ms, SDL_GetTicksNS(), S.speed);
}

void rec_finish();

void pause_at(double ms)
{
    stop_audio();
    S.pause_ms = std::max(t_min(), std::min(S.song_ms, ms));
    take_commit();
    if (S.rec) rec_finish();
}

void toggle_play()
{
    if (S.playing) pause_at(pos_now());
    else play_from(start_at(S.pause_ms >= S.song_ms - 1.0 ? 0.0 : S.pause_ms));
}

void seek(double ms)
{
    if (S.playing) {
        take_commit();
        play_from(ms);
    } else
        S.pause_ms = std::max(t_min(), std::min(S.song_ms, ms));
}

// The clock: the song's heard position read with SDL's time, once a frame (RhClock: a line fitted through the readings, so an input event's
// instant has its song time; the output's blocks make the readings step).
void clock_frame()
{
    if (!S.playing) return;
    const u64 now = SDL_GetTicksNS();
    f64 h;
    if (!app_audio_rhythm_clock(S.env.audio, &h)) {   // (the song ran out)
        pause_at(S.song_ms);
        return;
    }
    const double meas = h * 1000.0;
    rh_clock_observe(&S.clock, meas, now);
    if (S.click_pend && meas >= 0.0) {   // (a start in the lead-in: the song has started; the click from its render position)
        S.click_pend = false;
        app_audio_rhythm_click(S.env.audio, &S.clk[S.clk_slot].au, meas / 1000.0);
    }
    static const bool every = SDL_getenv("SM_RHS_LOG_CLOCK") != nullptr;   // (dev: every reading: "rhclock NS HEARD_MS", for timing checks)
    if (every) fprintf(stderr, "rhclock %llu %.3f\n", (unsigned long long)now, meas);
    static u64 last_log;
    if (SDL_getenv("SM_RHS_LOG") && now - last_log > 1000000000ull) {   // (dev: the clock against the wall, once a second)
        last_log = now;
        fprintf(stderr, "rhythm studio: clock %.1f ms (heard %.1f, rate %.4f), wall %.1f ms\n", rh_clock_at(&S.clock, now), meas, S.clock.rate, (double)now / 1e6);
    }
}

// The click track's source: the Beats screen's taps, or on the takes screen the chart's notes (the player's "plays tap sounds for notes
// when playing the audio on the timeline so i can audibly hear if my notes are correctly aligned"): one sound per note time, notes
// within 10 ms of the last sound (a chord, a stick and a button together) sharing it. Not while recording; in the preview level too
// (with the fight: the match's sounds against the notes, the player's "so i can compare how the game audio in a match lines up").
bool click_on() { return S.screen == 2 ? S.note_click && !S.rec : S.click; }

void click_make()
{
    ClickBuf &c = S.clk[S.clk_slot ^= 1];
    const size_t n = (size_t)(S.song_ms * AU_RATE / 1000.0) + AU_RATE;
    c.pcm.assign(n, 0);
    const int len = AU_RATE * 25 / 1000;
    std::vector<double> at;
    if (S.screen == 2) {
        for (const ENote &e : S.cn)
            if (e.ms >= 0.0 && (at.empty() || e.ms - at.back() > 10.0)) at.push_back(e.ms);
    } else
        at = S.beats;
    for (size_t k = 0; k < at.size(); k++) {   // (one sound for every tap: taps follow the notes, there's no bar)
        const double f = S.screen == 2 ? 1500.0 : 2000.0, amp = 0.35;
        const size_t s0 = (size_t)(at[k] * AU_RATE / 1000.0);
        for (int i = 0; i < len && s0 + i < n; i++) {
            const double v = amp * sin(2.0 * M_PI * f * i / AU_RATE) * exp(-i / (len * 0.25));
            c.pcm[s0 + i] = (s16)std::max(-32767.0, std::min(32767.0, c.pcm[s0 + i] + v * 32767.0));
        }
    }
    c.au = AuPcm{ c.pcm.data(), (u32)n, AU_RATE, 1, 0, 0 };
    if (S.playing && S.env.audio && !S.click_pend) app_audio_rhythm_click(S.env.audio, &c.au, pos_now() / 1000.0);   // (the old one fades out: its buffer stays)
}

void delete_sel()
{
    if (S.sel < 0 || S.sel >= (int)S.beats.size()) return;
    Beats b = S.beats;
    b.erase(b.begin() + S.sel);
    S.sel = std::min(S.sel, (int)b.size() - 1);
    edit(b, "tap deleted");
}

void nudge_sel(double d)
{
    if (S.sel < 0 || S.sel >= (int)S.beats.size()) return;
    Beats b = S.beats;
    const double lo = S.sel > 0 ? b[S.sel - 1] + 1.0 : 0.0, hi = S.sel + 1 < (int)b.size() ? b[S.sel + 1] - 1.0 : S.song_ms;
    b[S.sel] = std::max(lo, std::min(hi, b[S.sel] + d));
    edit(b, "tap nudged");
}

// --- the beat screen -------------------------------------------------------------------------------------------------

ImU32 off_col(float d, int alpha)
{
    if (isnan(d)) return IM_COL32(170, 175, 195, alpha);
    const float a = fabsf(d);
    return a <= 8.0F ? IM_COL32(90, 230, 120, alpha) : a <= 20.0F ? IM_COL32(240, 210, 70, alpha) : IM_COL32(255, 90, 80, alpha);
}

void dashed_vline(ImDrawList *dl, float x, float y0, float y1, ImU32 col)
{
    for (float y = y0; y < y1; y += 9.0F) dl->AddLine(ImVec2(x, y), ImVec2(x, std::min(y1, y + 5.0F)), col, 1.5F);
}

// The playhead: white, an arrow at each end and its time in a box (the taps are coloured lines: it never looks like one).
void playhead(ImDrawList *dl, float x, float top, float bot, double ms)
{
    const ImU32 c = IM_COL32(255, 255, 255, 255);
    dl->AddRectFilled(ImVec2(x - 1.5F, top), ImVec2(x + 1.5F, bot), IM_COL32(0, 0, 0, 160));
    dl->AddLine(ImVec2(x, top), ImVec2(x, bot), c, 2.0F);
    dl->AddTriangleFilled(ImVec2(x - 8.0F, top), ImVec2(x + 8.0F, top), ImVec2(x, top + 10.0F), c);
    dl->AddTriangleFilled(ImVec2(x - 8.0F, bot), ImVec2(x + 8.0F, bot), ImVec2(x, bot - 10.0F), c);
    char b[32];
    snprintf(b, sizeof b, "%d:%06.3f", (int)(ms / 60000.0), fmod(ms / 1000.0, 60.0));
    const ImVec2 ts = ImGui::CalcTextSize(b);
    dl->AddRectFilled(ImVec2(x + 10.0F, top + 2.0F), ImVec2(x + 14.0F + ts.x, top + 4.0F + ts.y), c, 3.0F);
    dl->AddText(ImVec2(x + 12.0F, top + 3.0F), IM_COL32(10, 10, 20, 255), b);
}

void timeline(ImVec2 p0, ImVec2 sz)
{
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImGuiIO &io = ImGui::GetIO();
    const float ruler_h = 22.0F, W = sz.x, top = p0.y, bot = p0.y + sz.y;
    const float ons_h = sz.y * 0.2F, wav0 = top + ruler_h + 4.0F, wav1 = bot - ons_h - 4.0F;
    auto X = [&](double ms) { return p0.x + (float)((ms - S.view0) / S.span * W); };
    auto MS = [&](float x) { return S.view0 + (double)(x - p0.x) / W * S.span; };
    // the ruler: a click or drag there seeks (playing or paused; paused, a drag scrubs: snapped, a grain at each step)
    ImGui::SetCursorScreenPos(p0);
    ImGui::InvisibleButton("##ruler", ImVec2(W, ruler_h));
    if (ImGui::IsItemActivated()) S.scrub_last = NAN;
    if (ImGui::IsItemActive()) {
        const double m = MS(io.MousePos.x);
        if (!S.playing) scrub_to(m, scrub_step());
        else if (ImGui::IsItemActivated()) seek(m);
    }
    const bool ruler_act = ImGui::IsItemActive();
    const bool ruler_hov = ImGui::IsItemHovered();
    // the body
    ImGui::SetCursorScreenPos(ImVec2(p0.x, p0.y + ruler_h));
    ImGui::InvisibleButton("##timeline", ImVec2(W, sz.y - ruler_h), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    const bool hov = ImGui::IsItemHovered();
    const double play = pos_now();
    if (S.follow && S.playing && S.drag < 0 && (play < S.view0 || play > S.view0 + S.span * 0.8)) S.view0 = play - S.span * 0.2;
    if (hov || ruler_hov) {   // the wheel zooms about the mouse; shift + wheel, a sideways wheel or the middle button scroll
        const double at = MS(io.MousePos.x);
        if (io.MouseWheel != 0.0F && !io.KeyShift) {
            S.span = std::max(300.0, std::min(S.song_ms + 2000.0, S.span * pow(0.85, io.MouseWheel)));
            S.view0 = at - (io.MousePos.x - p0.x) / W * S.span;
        }
        const float h = io.KeyShift ? io.MouseWheel : io.MouseWheelH;
        if (h != 0.0F) S.view0 -= h * S.span * 0.1;
        if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) S.view0 -= io.MouseDelta.x / W * S.span;
    }
    S.view0 = std::max(-S.span * 0.5, std::min(S.song_ms - S.span * 0.5, S.view0));
    dl->PushClipRect(p0, ImVec2(p0.x + W, bot), true);
    dl->AddRectFilled(p0, ImVec2(p0.x + W, bot), IM_COL32(12, 13, 20, 255));
    // the ruler's seconds
    dl->AddRectFilled(p0, ImVec2(p0.x + W, top + ruler_h), IM_COL32(26, 29, 42, 255));
    {
        static const double kSteps[] = { 100, 250, 500, 1000, 2000, 5000, 10000, 30000, 60000 };
        double step = kSteps[0];
        for (double st : kSteps)
            if (st / S.span * W >= 70.0) { step = st; break; }
        for (double t = floor(S.view0 / step) * step; t <= S.view0 + S.span; t += step) {
            if (t < 0.0) continue;
            const float x = X(t);
            dl->AddLine(ImVec2(x, top + ruler_h - 6.0F), ImVec2(x, top + ruler_h), IM_COL32(160, 170, 200, 255));
            char b[24];
            if (step >= 1000.0) snprintf(b, sizeof b, "%d:%02d", (int)(t / 60000.0), (int)fmod(t / 1000.0, 60.0));
            else snprintf(b, sizeof b, "%.2f", t / 1000.0);
            dl->AddText(ImVec2(x + 3.0F, top + 3.0F), IM_COL32(160, 170, 200, 255), b);
        }
    }
    // the waveform, as the view setting draws it (classic: its bass, warm, when asked)
    wave_draw(dl, 0, p0.x, W, wav0, wav1, S.view0, S.span, S.show_bass);
    // the song's note attacks (its onset envelope) along the bottom
    if (S.ons.n) {
        const float base = bot - 2.0F;
        for (int x = 0; x < (int)W; x++) {
            int a = (int)(MS(p0.x + x) / S.ons.hop_ms), b = std::max(a + 1, (int)(MS(p0.x + x + 1) / S.ons.hop_ms));
            if (b <= 0 || a >= S.ons.n) continue;
            a = std::max(0, a), b = std::min(S.ons.n, b);
            float v = 0.0F;
            for (int i = a; i < b; i++) v = std::max(v, S.ons.env[i]);
            if (v > 0.2F) dl->AddLine(ImVec2(p0.x + x + 0.5F, base), ImVec2(p0.x + x + 0.5F, base - std::min(1.0F, v / 6.0F) * ons_h), IM_COL32(80, 200, 230, 220));
        }
    }
    // the taps, coloured by their distance to the note's attack (its ms when there's room)
    int hot = -1;
    const double vis_gap = S.beats.size() >= 2 ? (S.beats.back() - S.beats.front()) / (S.beats.size() - 1) / S.span * W : 0.0;
    const bool take_on = !S.take.empty();
    const double ta = take_on ? S.take.front() : 0, tz = take_on ? S.take.back() : 0;
    for (int k = 0; k < (int)S.beats.size(); k++) {
        const float x = X(S.beats[k]);
        if (x < p0.x - 2.0F || x > p0.x + W + 2.0F) continue;
        if (hov && fabsf(io.MousePos.x - x) < 5.0F) hot = k;
    }
    // paused, the playhead under the mouse (nearer than a tap): it drags (a scrub)
    const float ph_x = X(play);
    const bool ph_hot = !S.playing && hov && S.drag < 0 && fabsf(io.MousePos.x - ph_x) < 6.0F &&
                        (hot < 0 || fabsf(io.MousePos.x - ph_x) <= fabsf(io.MousePos.x - X(S.beats[hot])));
    if (ph_hot || S.ph_drag) hot = -1;
    for (int k = 0; k < (int)S.beats.size(); k++) {
        const float x = X(S.beats[k]);
        if (x < p0.x - 2.0F || x > p0.x + W + 2.0F) continue;
        const bool under_take = take_on && S.beats[k] >= ta - 60.0 && S.beats[k] <= tz + 60.0;
        ImU32 col = off_col(S.off[k], under_take ? 70 : 235);
        if (k == S.sel || k == S.drag) col = IM_COL32(90, 220, 255, 255);
        else if (k == hot) col = IM_COL32(255, 240, 170, 255);
        dl->AddLine(ImVec2(x, wav0), ImVec2(x, wav1), col, k == S.sel ? 3.0F : 2.0F);
        dl->AddCircleFilled(ImVec2(x, wav0), 3.5F, col);
        if (vis_gap > 34.0 && !isnan(S.off[k])) {
            char b[24];
            snprintf(b, sizeof b, "%+.0f", S.off[k]);
            dl->AddText(ImVec2(x + 3.0F, wav1 - 15.0F), col, b);
        }
    }
    for (double t : S.take) dl->AddLine(ImVec2(X(t), wav0), ImVec2(X(t), wav1), IM_COL32(255, 140, 40, 255), 2.0F);
    // paused, the mouse over empty timeline: where a click adds a tap (snapped: to the note it would land on)
    S.ghost_x = -1.0F;
    double ghost_ms = 0.0;
    if (!S.playing && hov && hot < 0 && S.drag < 0 && !ph_hot && !S.ph_drag) {
        const double raw = MS(io.MousePos.x), px_ms = S.span / W * 8.0;
        ghost_ms = snap_tap(raw, std::min(kNoteWin, std::max(2.0, px_ms)));
        S.ghost_x = X(ghost_ms);
        dashed_vline(dl, S.ghost_x, wav0, wav1, IM_COL32(255, 255, 255, 150));
        dl->AddText(ImVec2(S.ghost_x + 4.0F, wav0 + 2.0F), IM_COL32(255, 255, 255, 190), "+ tap");
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }
    playhead(dl, X(play), top + ruler_h, bot, play);
    if (!S.playing && (S.ph_drag || ruler_act)) {   // (a scrub: its step under the time)
        char b[48];
        snprintf(b, sizeof b, "step %s", rh_scrub_step_name(scrub_step()));
        dl->AddText(ImVec2(X(play) + 12.0F, top + ruler_h + 22.0F), IM_COL32(255, 255, 255, 220), b);
    }
    dl->PopClipRect();
    // the mouse on the body: the paused playhead drags (a scrub); a tap drags; empty, paused: a click adds a tap; empty, playing: a click
    // seeks; a right-click deletes a tap
    if ((hov && hot >= 0) || ph_hot || S.ph_drag) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    if (S.ph_drag && ImGui::IsItemActive() && !S.playing) scrub_to(MS(io.MousePos.x), scrub_step());
    if (S.ph_drag && !ImGui::IsItemActive()) S.ph_drag = false;
    if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        if (ph_hot) S.ph_drag = true, S.scrub_last = NAN, scrub_to(MS(io.MousePos.x), scrub_step());
        else if (hot >= 0) S.drag = hot, S.sel = hot, S.drag_from = S.beats, S.dragged = false;
        else if (!S.playing) {
            Beats b = S.beats;
            b.insert(std::upper_bound(b.begin(), b.end(), ghost_ms), ghost_ms);
            S.sel = (int)(std::lower_bound(b.begin(), b.end(), ghost_ms) - b.begin());
            edit(b, "tap added");
        } else
            seek(MS(io.MousePos.x)), S.sel = -1;
    }
    if (S.drag >= 0 && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 1.0F)) {
        Beats b = S.drag_from;
        const double lo = S.drag > 0 ? b[S.drag - 1] + 1.0 : 0.0, hi = S.drag + 1 < (int)b.size() ? b[S.drag + 1] - 1.0 : S.song_ms;
        b[S.drag] = std::max(lo, std::min(hi, MS(io.MousePos.x)));
        S.beats = b, S.dragged = true;
    }
    if (S.drag >= 0 && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
        if (S.dragged) {
            const Beats moved = S.beats;
            S.beats = S.drag_from;
            edit(moved, "tap moved");
        }
        S.drag = -1;
    }
    if (hov && hot >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) S.sel = hot, delete_sel();
    if (hov && hot >= 0) {
        if (!isnan(S.off[hot]))
            ImGui::SetTooltip("tap %d   %.3f s   %+.1f ms from the note's attack (%s)", hot + 1, S.beats[hot] / 1000.0, S.off[hot],
                              S.off[hot] > 0.5F ? "late" : S.off[hot] < -0.5F ? "early" : "on it");
        else ImGui::SetTooltip("tap %d   %.3f s   no clear attack within %.0f ms", hot + 1, S.beats[hot] / 1000.0, kNoteWin);
    } else if (ruler_hov) ImGui::SetTooltip("click or drag: move the playhead");
}

// A row a beat: the song's attacks from -150 to +150 ms around it. Beats on the attacks make one bright column down the middle; the mean
// over every beat on top shows a steady lean early or late.
void beat_stack(ImVec2 p0, ImVec2 sz)
{
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float W = sz.x, R = 150.0F;
    dl->AddRectFilled(p0, ImVec2(p0.x + W, p0.y + sz.y), IM_COL32(12, 13, 20, 255));
    dl->AddText(ImVec2(p0.x + 4.0F, p0.y + 2.0F), IM_COL32(200, 205, 225, 255), "tap stack: the song's attacks around each tap (-150..+150 ms)");
    if (!S.ons.n || S.beats.empty()) return;
    const float g0 = p0.y + 18.0F, mean_h = 40.0F, rows0 = g0 + mean_h + 6.0F;
    const int cols = (int)(2.0F * R / S.ons.hop_ms);
    const float cw = W / cols;
    // the mean (every beat)
    std::vector<float> mean(cols, 0.0F);
    for (double b : S.beats)
        for (int c = 0; c < cols; c++) {
            const int i = (int)((b - R) / S.ons.hop_ms) + c;
            if (i >= 0 && i < S.ons.n) mean[c] += S.ons.env[i] / S.beats.size();
        }
    const float mm = std::max(0.5F, *std::max_element(mean.begin(), mean.end()));
    for (int c = 0; c + 1 < cols; c++)
        dl->AddLine(ImVec2(p0.x + c * cw, g0 + mean_h - mean[c] / mm * mean_h), ImVec2(p0.x + (c + 1) * cw, g0 + mean_h - mean[c + 1] / mm * mean_h),
                    IM_COL32(80, 200, 230, 255), 1.5F);
    // the rows: the beats around the view's middle (or the selected one)
    const float avail = p0.y + sz.y - rows0;
    const int nrows = std::max(1, std::min((int)S.beats.size(), (int)(avail / 4.0F)));
    const float rh = std::min(12.0F, avail / nrows);
    const double centre = S.sel >= 0 ? S.beats[S.sel] : S.view0 + S.span * 0.5;
    int first = (int)(std::lower_bound(S.beats.begin(), S.beats.end(), centre) - S.beats.begin()) - nrows / 2;
    first = std::max(0, std::min((int)S.beats.size() - nrows, first));
    for (int r = 0; r < nrows; r++) {
        const int k = first + r;
        const double b = S.beats[k];
        const float y = rows0 + r * rh;
        for (int c = 0; c < cols; c++) {
            const int i = (int)((b - R) / S.ons.hop_ms) + c;
            const float v = i >= 0 && i < S.ons.n ? std::min(1.0F, S.ons.env[i] / 5.0F) : 0.0F;
            if (v > 0.04F) dl->AddRectFilled(ImVec2(p0.x + c * cw, y), ImVec2(p0.x + (c + 1) * cw + 0.5F, y + rh - (rh > 4 ? 1.0F : 0.0F)),
                                             IM_COL32((int)(40 + 215 * v), (int)(60 + 180 * v), (int)(90 + 140 * v), 255));
        }
        if (k == S.sel) dl->AddRect(ImVec2(p0.x, y), ImVec2(p0.x + W, y + rh), IM_COL32(255, 255, 255, 200));
    }
    const float cx = p0.x + W * 0.5F;
    dl->AddLine(ImVec2(cx, g0), ImVec2(cx, p0.y + sz.y), IM_COL32(255, 255, 255, 120));
    for (int ms = -100; ms <= 100; ms += 50)
        if (ms) dl->AddLine(ImVec2(cx + ms / (2.0F * R) * W, g0), ImVec2(cx + ms / (2.0F * R) * W, g0 + 6.0F), IM_COL32(255, 255, 255, 90));
    // a click on a row selects that beat and shows it
    ImGui::SetCursorScreenPos(ImVec2(p0.x, rows0));
    ImGui::InvisibleButton("##stack", ImVec2(W, std::max(1.0F, avail)));
    if (ImGui::IsItemClicked()) {
        const int r = (int)((ImGui::GetIO().MousePos.y - rows0) / rh);
        if (r >= 0 && r < nrows) S.sel = first + r, S.view0 = S.beats[S.sel] - S.span * 0.5;
    }
}

// The whole song: its waveform, the tapped beats' density, the view; a click or drag moves the view.
void overview(ImVec2 p0, ImVec2 sz)
{
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImGui::SetCursorScreenPos(p0);
    ImGui::InvisibleButton("##overview", sz);
    if (S.song_ms <= 0.0) return;
    const float W = sz.x, mid = p0.y + sz.y * 0.5F;
    dl->AddRectFilled(p0, ImVec2(p0.x + W, p0.y + sz.y), IM_COL32(18, 20, 30, 255));
    const double per = S.song_ms / W;
    for (int x = 0; x < (int)W; x++) {
        const int a = (int)(x * per), b = std::min((int)S.hi.size(), (int)((x + 1) * per) + 1);
        float h = 0.0F;
        for (int i = a; i < b; i += std::max(1, (b - a) / 64)) h = std::max(h, std::max(S.hi[i], -S.lo[i]) / S.peak);
        dl->AddLine(ImVec2(p0.x + x + 0.5F, mid - h * sz.y * 0.45F), ImVec2(p0.x + x + 0.5F, mid + h * sz.y * 0.45F + 1.0F), IM_COL32(80, 90, 120, 255));
    }
    for (double t : S.beats) {
        const float x = p0.x + (float)(t / S.song_ms * W);
        dl->AddLine(ImVec2(x, p0.y + sz.y - 5.0F), ImVec2(x, p0.y + sz.y), IM_COL32(90, 230, 120, 200));
    }
    const float v0 = p0.x + (float)(S.view0 / S.song_ms * W), v1 = p0.x + (float)((S.view0 + S.span) / S.song_ms * W);
    dl->AddRect(ImVec2(v0, p0.y), ImVec2(std::max(v0 + 2.0F, v1), p0.y + sz.y), IM_COL32(255, 255, 255, 200));
    const float px = p0.x + (float)(pos_now() / S.song_ms * W);
    dl->AddLine(ImVec2(px, p0.y), ImVec2(px, p0.y + sz.y), IM_COL32(255, 255, 255, 255), 2.0F);
    if (ImGui::IsItemActive()) S.view0 = (ImGui::GetIO().MousePos.x - p0.x) / W * S.song_ms - S.span * 0.5, S.follow = false;
}

void studio_cfg_save();

// The waveform's view and scrubbing (Beats and Takes, saved in studio.toml): the view, the attacks overlay, scrub on or off, the step.
void wave_controls()
{
    static const char *const kViews[] = { "Classic", "Bands", "Spectrogram" };
    ImGui::SetNextItemWidth(118);
    if (ImGui::Combo("##wview", &S.wave_view, kViews, 3)) {
        if (S.wave_view == 2) spec_start();
        studio_cfg_save();
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("the waveform's view\nClassic: the song's waveform\nBands: low (< %.0f Hz, blue: kicks, bass), mid (orange: snares, voices, "
                          "keys) and high (> %.1f kHz, white: hats, cymbals, a click's crack) in lanes of their own\nSpectrogram: the song's "
                          "spectrum over time (low notes at the bottom, a log axis): pitched notes are lines, drum hits columns",
                          RH_BAND_LO_HZ, RH_BAND_HI_HZ / 1000.0);
    ImGui::SameLine();
    ImGui::BeginDisabled(S.wave_view == 0);
    if (ImGui::Checkbox("attacks", &S.wave_attacks)) studio_cfg_save();
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("each band's attacks: where its level jumps (a notch in its colour), to set a note against the nearest attack");
    ImGui::SameLine();
    if (ImGui::Checkbox("scrub", &S.scrub)) studio_cfg_save();
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("paused, dragging the playhead or the ruler plays a short grain of the song where it lands; the playhead snaps to a "
                          "step that follows the zoom (shift: 1 ms, alt: free); , and . step it");
    ImGui::SameLine();
    ImGui::TextDisabled("step %s  , . nudge", rh_scrub_step_name(rh_scrub_step(S.scrub_px_ms, 4.0)));
    if (S.wave_view == 2 && SJ.started && !SJ.ready) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(1.0F, 0.85F, 0.6F, 1.0F), "spectrogram %d%%", SJ.spec.cols ? (int)(100.0 * SJ.done.load() / SJ.spec.cols) : 0);
    }
}

void beat_controls()
{
    if (ImGui::Button(S.playing ? "Pause" : "Play", ImVec2(70, 0))) toggle_play();
    ImGui::SameLine();
    if (ImGui::Button("|<")) seek(0.0), S.view0 = -200.0;
    ImGui::SameLine();
    ImGui::SetNextItemWidth(80);
    static const float kSpeeds[] = { 1.0F, 0.75F, 0.5F, 0.25F };
    char cur[16];
    snprintf(cur, sizeof cur, "%d%%", (int)lroundf(S.speed * 100.0F));
    if (ImGui::BeginCombo("##speed", cur)) {
        for (float sp : kSpeeds) {
            char l[16];
            snprintf(l, sizeof l, "%d%%", (int)lroundf(sp * 100.0F));
            if (ImGui::Selectable(l, sp == S.speed)) {
                S.speed = sp;
                if (S.playing) play_from(pos_now());
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    const double m = pos_now();
    ImGui::Text("%d:%06.3f / %d:%02d", (int)(m / 60000.0), fmod(m / 1000.0, 60.0), (int)(S.song_ms / 60000.0), (int)fmod(S.song_ms / 1000.0, 60.0));
    ImGui::SameLine(0, 18);
    if (ImGui::Checkbox("click", &S.click)) {
        if (S.click) click_make();
        else if (S.env.audio) app_audio_rhythm_click(S.env.audio, nullptr, 0.0);
    }
    ImGui::SameLine();
    ImGui::Checkbox("snap taps", &S.snap);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("a tap (key or click) moves onto the song's strongest note attack within 50 ms");
    ImGui::SameLine();
    ImGui::Checkbox("bass", &S.show_bass);
    ImGui::SameLine();
    ImGui::Checkbox("follow", &S.follow);
    ImGui::SameLine();
    latency_field("the output's latency, taken off every tap (--audio-offset-ms)");

    // the beats' fit to the song
    std::vector<float> d;
    for (float o : S.off)
        if (!isnan(o)) d.push_back(o);
    if (!d.empty()) {
        std::vector<float> s = d;
        std::nth_element(s.begin(), s.begin() + s.size() / 2, s.end());
        const float med = s[s.size() / 2];
        int good = 0;
        for (float o : d) good += fabsf(o) <= 10.0F;
        ImGui::Text("%d taps   on a note's attack: %d%% within 10 ms, median %+.1f ms (%d with no clear attack near)", (int)S.beats.size(),
                    (int)(100 * good / d.size()), med, (int)(S.beats.size() - d.size()));
        ImGui::SameLine();
        char b[48];
        snprintf(b, sizeof b, "Shift all %+.0f ms", -med);
        ImGui::BeginDisabled(fabsf(med) < 1.0F);
        if (ImGui::Button(b)) {
            Beats nb = S.beats;
            for (double &t : nb) t -= med;
            edit(nb, "every tap shifted");
        }
        ImGui::EndDisabled();
    } else
        ImGui::Text("%d taps", (int)S.beats.size());
    ImGui::SameLine(0, 18);
    ImGui::BeginDisabled(S.beats.empty());
    if (ImGui::Button("Snap to attacks")) {
        Beats nb = S.beats;
        auto one = [&](double &t) {
            f32 st;
            const double p = rh_onset_peak(&S.ons, t, 40.0, &st);
            if (st > 1.5F) t = p;
        };
        if (S.sel >= 0 && S.sel < (int)nb.size()) one(nb[S.sel]);
        else
            for (double &t : nb) one(t);
        std::sort(nb.begin(), nb.end());
        edit(nb, S.sel >= 0 ? "the selected tap snapped" : "every tap snapped to its note's attack (within 40 ms)");
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("the selected tap, else every tap");
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(S.undo.empty());
    if (ImGui::Button("Undo")) undo_redo(true);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(S.redo.empty());
    if (ImGui::Button("Redo")) undo_redo(false);
    ImGui::EndDisabled();
    ImGui::SameLine(0, 18);
    ImGui::TextDisabled("Space play  T/J tap  paused: click adds a tap  ruler: seek  paused: drag the playhead or ruler to scrub  , . step  drag move  "
                        "right-click/Del delete  arrows nudge  wheel zoom");
}

void beat_screen()
{
    if (!S.pcm) {
        ImGui::TextDisabled("%s", S.cur < 0 ? "pick a song" : "this song couldn't be decoded");
        return;
    }
    beat_controls();
    wave_controls();
    ImGui::SameLine(0, 18);
    if (!S.take.empty()) ImGui::TextColored(ImVec4(1.0F, 0.6F, 0.2F, 1.0F), "tapping: %d taps (they replace the beats they cover when you pause)", (int)S.take.size());
    else ImGui::TextColored(S.msg_err ? ImVec4(1.0F, 0.4F, 0.35F, 1.0F) : ImVec4(0.65F, 0.7F, 0.82F, 1.0F), "%s", S.msg.c_str());
    const ImVec2 p0 = ImGui::GetCursorScreenPos(), av = ImGui::GetContentRegionAvail();
    const float ov_h = 44.0F, stack_w = std::max(220.0F, av.x * 0.22F), gap = 8.0F;
    const ImVec2 tl_sz(av.x - stack_w - gap, av.y - ov_h - gap);
    timeline(p0, tl_sz);
    beat_stack(ImVec2(p0.x + tl_sz.x + gap, p0.y), ImVec2(stack_w, tl_sz.y));
    overview(ImVec2(p0.x, p0.y + tl_sz.y + gap), ImVec2(av.x, ov_h));
}

// --- the takes screen ------------------------------------------------------------------------------------------------
// The chart's notes and the takes they're made from. A take is a play-along recording of the pad's hits (rhythm_take.h's detector, the one
// the rhythm mode judges with), in SONG time: the song's clock at the pad's sample, less the latency scaled by the speed (rh_take_song_ms),
// so a 0.8x take lines up with the song at 1x. Rows (top to bottom): the chart, the combine's proposal, the take being recorded, the takes;
// a row is ten lanes. Notes go from the takes (or the proposal) into the chart by selecting them (click, shift/cmd-click, a box) and Enter.

const float kTakeLaneH = 10.0F;   // a take row's lane (the recording row's too): 6 px was too thin to read the hits and holds

const ImU32 kLaneCol[RH_LANES] = {
    IM_COL32(80, 220, 110, 255), IM_COL32(235, 80, 80, 255),  IM_COL32(235, 235, 242, 255), IM_COL32(170, 175, 195, 255), IM_COL32(90, 150, 255, 255),
    IM_COL32(120, 200, 255, 255), IM_COL32(185, 100, 240, 255), IM_COL32(150, 150, 150, 255), IM_COL32(245, 150, 60, 255), IM_COL32(120, 210, 190, 255),
};

std::string takes_dir()
{
    std::string p = S.chart_path;
    if (p.size() > 5 && p.compare(p.size() - 5, 5, ".toml") == 0) p.resize(p.size() - 5);
    return p + ".takes";
}

void load_takes()
{
    for (TakeRow &r : S.takes) rh_take_free(&r.t);
    S.takes.clear();
    const std::string dir = takes_dir();
    DIR *d = opendir(dir.c_str());
    if (!d) return;
    while (dirent *e = readdir(d)) {
        const std::string n = e->d_name;
        if (n.size() < 6 || n.compare(n.size() - 5, 5, ".toml") != 0 || n == "notes.toml" || n == "state.toml") continue;   // (notes.toml: the section notes; state.toml: takes_state_load)
        std::string text;
        if (!read_text(dir + "/" + n, text)) continue;
        TakeRow r;
        char err[200];
        if (rh_take_parse(&r.t, text.c_str(), err, sizeof err)) {
            fprintf(stderr, "rhythm studio: %s/%s: %s\n", dir.c_str(), n.c_str(), err);
            rh_take_free(&r.t);
            continue;
        }
        if (!r.t.id) r.t.id = atoi(n.c_str());
        r.file = dir + "/" + n;
        r.sel.assign((size_t)r.t.n, 0);
        S.takes.push_back(r);
    }
    closedir(d);
    std::sort(S.takes.begin(), S.takes.end(), [](const TakeRow &a, const TakeRow &b) { return a.t.id < b.t.id; });
    takes_state_load();
}

// --- the takes' collapsed state: <chart>.takes/state.toml (rhstudio_edit.h), the take numbers folded into the "Collapsed" group ----------
std::string takes_state_path() { return takes_dir() + "/state.toml"; }

void takes_state_load()
{
    S.paste_mode = false, S.coll_open = S.tstate_bad = false;
    rhedit::TakesState st;
    std::string err;
    if (!rhedit::takes_state_load(takes_state_path(), &st, &err)) {   // (kept as it is: fix it, or delete it, to fold takes here)
        S.tstate_bad = true;
        fprintf(stderr, "rhythm studio: %s\n", err.c_str());
        return say("takes state: " + err, true);
    }
    for (TakeRow &r : S.takes) r.collapsed = std::binary_search(st.collapsed.begin(), st.collapsed.end(), (int)r.t.id);
    S.coll_open = st.open;
}

// Written whenever a take is folded or unfolded, the group opened or closed, or a folded take deleted (the takes there now only).
void takes_state_save()
{
    if (S.cur < 0) return;
    if (S.tstate_bad) return say(takes_state_path() + " doesn't parse: fix or delete it to keep the collapsed takes", true);
    rhedit::TakesState st;
    for (const TakeRow &r : S.takes)
        if (r.collapsed) st.collapsed.push_back((int)r.t.id);
    std::sort(st.collapsed.begin(), st.collapsed.end());
    st.open = S.coll_open && !st.collapsed.empty();
    if (!st.collapsed.empty()) mkdir((S.user_dir + "/rhythm").c_str(), 0755), mkdir(takes_dir().c_str(), 0755);
    std::string err;
    if (!rhedit::takes_state_save(st, takes_state_path(), &err)) say("takes state: " + err, true);
}

// Take k folded into the "Collapsed" group or back out of it (its notes deselected).
void take_collapse(int k, bool on)
{
    if (k < 0 || k >= (int)S.takes.size()) return;
    TakeRow &r = S.takes[(size_t)k];
    r.collapsed = on;
    std::fill(r.sel.begin(), r.sel.end(), 0);
    takes_state_save();
    char m[160];
    snprintf(m, sizeof m, on ? "take %d collapsed%s" : "take %d back in the takes", (int)r.t.id,
             on && !S.coll_open ? " (\"Collapsed\" under the takes: click it to show)" : "");
    say(m);
}

// --- the section notes: text on spans of the song (Sect), <chart>.takes/notes.toml (rhythm_sections.h) ----------------------------------
std::string secs_path() { return takes_dir() + "/notes.toml"; }

void secs_load()
{
    S.secs.clear();
    S.secs_dirty = S.secs_bad = false;
    S.sec_sel = S.sec_drag = S.sec_mode = S.sec_edit = S.sec_menu = -1;
    S.sec_play_end = -1.0;
    RhSections r{};
    char err[600];
    if (rh_sections_load(&r, secs_path().c_str(), err, sizeof err)) {   // (kept as it is: fix it, or delete it, to make notes here)
        S.secs_bad = true;
        fprintf(stderr, "rhythm studio: %s\n", err);
        return say(std::string("section notes: ") + err, true);
    }
    for (s32 i = 0; i < r.n; i++) S.secs.push_back(Sect{ r.v[i].start_ms, r.v[i].end_ms, r.v[i].text });
    rh_sections_free(&r);
    std::stable_sort(S.secs.begin(), S.secs.end(), [](const Sect &x, const Sect &y) { return x.a < y.a || (x.a == y.a && x.b < y.b); });
}

// Written atomically (rh_sections_save); no notes left removes the file. False: not written (said).
bool secs_save()
{
    if (S.cur < 0) return false;
    if (S.secs_bad) return say(secs_path() + " doesn't parse: fix or delete it to save section notes", true), false;
    if (!S.secs.empty()) mkdir((S.user_dir + "/rhythm").c_str(), 0755), mkdir(takes_dir().c_str(), 0755);
    RhSections r{};
    bool ok = true;
    for (const Sect &e : S.secs) ok = ok && rh_sections_add(&r, e.a, e.b, e.text.c_str());
    char err[600] = "out of memory";
    ok = ok && rh_sections_save(&r, secs_path().c_str(), err, sizeof err);
    rh_sections_free(&r);
    if (!ok) return say(std::string("section notes: ") + err, true), false;
    S.secs_dirty = false;
    fprintf(stderr, "rhythm studio: %d section notes saved as %s\n", (int)S.secs.size(), secs_path().c_str());
    return true;
}

// The section notes replaced (one undo step with the chart's notes: NSnap), kept in order; `sel` (an index into nv) stays selected.
void secs_set(std::vector<Sect> nv, const char *what, int sel = -1)
{
    S.nundo.push_back(NSnap{ S.cn, S.secs, {}, S.areas });
    if (S.nundo.size() > 300) S.nundo.erase(S.nundo.begin());
    S.nredo.clear();
    std::vector<int> ord(nv.size());
    for (size_t k = 0; k < ord.size(); k++) ord[k] = (int)k;
    std::stable_sort(ord.begin(), ord.end(), [&](int x, int y) { return nv[x].a < nv[y].a || (nv[x].a == nv[y].a && nv[x].b < nv[y].b); });
    S.secs.clear();
    S.sec_sel = -1;
    for (size_t k = 0; k < ord.size(); k++) {
        if (ord[k] == sel) S.sec_sel = (int)k;
        S.secs.push_back(std::move(nv[ord[k]]));
    }
    S.secs_dirty = true;
    say(what);
}

std::string fmt_ms(double ms)
{
    char b[32];   // ("-0:01.500" in the lead-in)
    const double a = fabs(ms);
    snprintf(b, sizeof b, "%s%d:%06.3f", ms < -0.0005 ? "-" : "", (int)(a / 60000.0), fmod(a / 1000.0, 60.0));
    return b;
}

// The editor on a note (-2: a new one over a..b, song ms).
void sec_edit_begin(int idx, double a, double b, const std::string &text)
{
    S.sec_edit = idx, S.sec_edit_open = true;
    S.sec_ea = std::max(0.0, std::min(a, b)) / 1000.0, S.sec_eb = std::max(0.0, std::max(a, b)) / 1000.0;
    S.sec_buf.assign(std::max<size_t>(16384, text.size() + 4096), 0);
    memcpy(S.sec_buf.data(), text.data(), text.size());
}

// N: a new note over the selected notes' span (the chart's, the proposal's, the takes'), else at the playhead (a point).
void sec_new()
{
    double lo = 1e300, hi = -1e300;
    for (const ENote &e : S.cn)
        if (e.sel) lo = std::min(lo, e.ms), hi = std::max(hi, e.ms);
    for (const ENote &e : S.pn)
        if (e.sel) lo = std::min(lo, e.ms), hi = std::max(hi, e.ms);
    for (const TakeRow &r : S.takes)
        for (s32 i = 0; i < r.t.n; i++)
            if (r.sel[(size_t)i]) lo = std::min(lo, r.t.note[i].ms), hi = std::max(hi, r.t.note[i].ms);
    if (lo > hi) lo = hi = pos_now();
    sec_edit_begin(-2, lo, hi, "");
}

void sec_delete(int i)
{
    if (i < 0 || i >= (int)S.secs.size()) return;
    std::vector<Sect> nv = S.secs;
    nv.erase(nv.begin() + i);
    secs_set(nv, "section note deleted");
}

// A note's span played (P, the menu): from its start; at its end paused back at its start (a point note plays on).
void sec_play(int i)
{
    if (i < 0 || i >= (int)S.secs.size() || S.rec) return;
    const Sect &e = S.secs[i];
    S.sec_play_a = e.a, S.sec_play_end = e.b > e.a ? e.b : -1.0;
    if (S.playing) seek(e.a);
    else play_from(e.a);
}

// The editor: the span (seconds) and the text, multi-line; OK (ctrl/cmd + Enter), Cancel (Esc), Delete.
void sec_editor()
{
    if (S.sec_edit_open) ImGui::OpenPopup("Section note"), S.sec_edit_open = false;
    const ImGuiIO &io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5F, io.DisplaySize.y * 0.4F), ImGuiCond_Appearing, ImVec2(0.5F, 0.5F));
    if (!ImGui::BeginPopupModal("Section note", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        S.sec_edit = -1;
        return;
    }
    const bool isnew = S.sec_edit == -2;
    ImGui::TextUnformatted(isnew ? "A new section note" : "Section note");
    ImGui::SetNextItemWidth(120);
    ImGui::InputDouble("start s", &S.sec_ea, 0.1, 1.0, "%.3f");
    ImGui::SameLine();
    ImGui::TextDisabled("%s", fmt_ms(S.sec_ea * 1000.0).c_str());
    ImGui::SameLine(0, 16);
    ImGui::SetNextItemWidth(120);
    ImGui::InputDouble("end s", &S.sec_eb, 0.1, 1.0, "%.3f");
    ImGui::SameLine();
    ImGui::TextDisabled("%s", fmt_ms(S.sec_eb * 1000.0).c_str());
    S.sec_ea = std::max(0.0, S.sec_ea), S.sec_eb = std::max(0.0, S.sec_eb);
    if (S.sec_eb * 1000.0 > S.song_ms + 1.0 || S.sec_ea * 1000.0 > S.song_ms + 1.0) ImGui::TextColored(ImVec4(1.0F, 0.75F, 0.35F, 1.0F), "past the song's end (%s): kept, drawn at the end", fmt_ms(S.song_ms).c_str());
    else if (S.sec_ea == S.sec_eb) ImGui::TextDisabled("start = end: a point note");
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::InputTextMultiline("##sectext", S.sec_buf.data(), S.sec_buf.size(), ImVec2(520, 150));
    ImGui::TextDisabled("Enter: a new line   ctrl/cmd + Enter: OK   Esc: cancel");
    bool ok = ImGui::Button("OK", ImVec2(80, 0)) || ((io.KeyCtrl || io.KeySuper) && ImGui::IsKeyPressed(ImGuiKey_Enter, false));
    ImGui::SameLine();
    const bool cancel = ImGui::Button("Cancel", ImVec2(80, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    bool del = false;
    if (!isnew) {
        ImGui::SameLine(0, 30);
        del = ImGui::Button("Delete", ImVec2(80, 0));
    }
    if (ok && !cancel && !del) {
        std::string text(S.sec_buf.data());
        while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
        double a = S.sec_ea * 1000.0, b = S.sec_eb * 1000.0;
        if (b < a) std::swap(a, b);
        std::vector<Sect> nv = S.secs;
        if (isnew) nv.push_back(Sect{ a, b, text }), secs_set(nv, "section note added", (int)nv.size() - 1);
        else if (S.sec_edit >= 0 && S.sec_edit < (int)nv.size()) {
            const Sect was = nv[S.sec_edit];
            nv[S.sec_edit] = Sect{ a, b, text };
            if (was.a != a || was.b != b || was.text != text) secs_set(nv, "section note edited", S.sec_edit);
        }
    }
    if (del && !isnew) sec_delete(S.sec_edit), S.sec_sel = -1;
    if (ok || cancel || del) {
        S.sec_edit = -1;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

int next_take_id()
{
    int m = 0;
    for (const TakeRow &r : S.takes) m = std::max(m, (int)r.t.id);
    return m + 1;
}

// A finished take written to <chart>.takes/<id>.toml and added as a row (it owns t's notes from here).
void take_store(RhTake &t)
{
    mkdir((S.user_dir + "/rhythm").c_str(), 0755);
    const std::string dir = takes_dir();
    mkdir(dir.c_str(), 0755);
    char *txt = rh_take_text(&t);
    const std::string path = dir + "/" + std::to_string((int)t.id) + ".toml";
    const bool ok = txt && write_text(path, txt);
    free(txt);
    if (S.secs_dirty) secs_save();   // (the section notes with the takes)
    TakeRow r;
    r.t = t;
    r.file = path;
    r.sel.assign((size_t)t.n, 0);
    S.takes.push_back(r);
    t = RhTake{};
    char m[600];
    snprintf(m, sizeof m, "take %d: %d hits at %.2fx%s %s", (int)r.t.id, (int)r.t.n, (double)r.t.speed, ok ? ", saved as" : ": CAN'T WRITE", path.c_str());
    say(m, !ok);
    fprintf(stderr, "rhythm studio: %s\n", m);
}

void take_date(RhTake &t)
{
    const time_t now = time(nullptr);
    struct tm lt;
    localtime_r(&now, &lt);
    strftime(t.date, sizeof t.date, "%Y-%m-%d %H:%M:%S", &lt);
}

void det_reset();
void lv_toggle();
void lv_start(double from);
const char *pads_timing();

void rec_start()
{
    if (!S.pcm || S.rec) return;
    if (!S.env.audio) return say("no audio output: can't play the song to record against", true);
    if (S.playing) pause_at(pos_now());
    rh_take_free(&S.rec_take);
    S.rec_take.id = next_take_id(), S.rec_take.speed = S.rec_speed, S.rec_take.latency_ms = S.latency_ms;
    take_date(S.rec_take);
    det_reset();
    snprintf(S.rec_take.timing, sizeof S.rec_take.timing, "%s", pads_timing());
    S.rec = true;
    S.speed = S.rec_speed;
    const double from = start_at(S.pause_ms >= S.song_ms - 1.0 ? 0.0 : S.pause_ms);
    S.rec_take.min_ms = from < 0.0 ? rh_take_song_ms(from, S.rec_take.latency_ms, S.rec_take.speed) : 0.0;   // (the lead-in's hits kept: negative ms)
    play_from(from);
    char m[160];
    snprintf(m, sizeof m, "recording take %d at %.2fx: play along on the pad (Space, R or Start stops)", (int)S.rec_take.id, (double)S.rec_speed);
    say(m);
}

// (pause_at's: the recording ends with the song)
void rec_finish()
{
    S.rec = false;
    {   // the holds still going: cut at the stop
        const double stop = rh_take_song_ms(S.pause_ms, S.rec_take.latency_ms, S.rec_take.speed);
        for (RecPad &p : S.pads) rh_take_close_holds(&S.rec_take, &p.det, stop);
    }
    if (S.rec_take.n == 0) {
        rh_take_free(&S.rec_take);
        return say("recording stopped: no hits, nothing saved");
    }
    take_store(S.rec_take);
}

// The pads: their hits (into the take while recording; always counted, so the screen shows a pad is read), Start on any toggling the
// recording on the takes screen. Every connected gamepad is read, each through its own detector, into the one take (rh_take_feed). A pad
// whose source has times gives its time-stamped changes (RhStudioEnv.pad_samples: each hit at its event's instant, its song time the
// clock's at that instant); else it's polled once a frame (the hit at the frame's time).
RhScript *dev_live = nullptr;   // $SM_RHS_REC_LIVE: a scripted pad for a live recording (frames from its start), then quit
u64 dev_live_t0 = 0;

// Every pad's detector afresh, on its kind of samples (a stream's is primed by its next poll).
void det_reset()
{
    for (RecPad &p : S.pads) {
        rh_detect_init(&p.det, &S.stick);
        p.det.changes = p.stream;
    }
}

// The timing the connected pads' hits get ("events", ...; "mixed" when they differ).
const char *pads_timing()
{
    const char *t = nullptr;
    for (const RecPad &p : S.pads)
        if (p.on) t = !t || !strcmp(t, p.timing) ? p.timing : "mixed";
    return t ? t : "frame";
}

// The preview's judge: a hit (lane, its song ms with the latency off) at the song's current tick; a lane let go (a hold's release).
void lv_press(int lane, double song_ms)
{
    if (!S.lv_play || !S.lv_chart) return;
    RhFire f;
    const s32 now = (s32)floor(pos_now() * 0.06);
    rh_play_press(S.lv_play, S.lv_chart, lane, song_ms * 0.06, now, &f);
}

void lv_release(int lane, double song_ms)
{
    if (!S.lv_play || !S.lv_chart) return;
    rh_play_release(S.lv_play, S.lv_chart, lane, song_ms * 0.06, (s32)floor(pos_now() * 0.06));
}

// The preview: the detector's last releases (a stick hold's end at its own time: rh_detect_release_ms), then a merged D-pad direction.
void pad_releases(const RecPad &rp)
{
    if (!S.lv_on || !S.playing || S.lv_report || (!rp.det.released && !rp.det.dpad_merged)) return;
    for (int l = 0; l < RH_LANES; l++)
        if (rp.det.released & (1u << l)) lv_release(l, rh_take_song_ms(pos_at((u64)llround(rh_detect_release_ms(&rp.det, l) * 1e6)), S.latency_ms, S.speed));
    if (rp.det.dpad_merged) lv_press(TTL_DPAD, rh_take_song_ms(pos_at((u64)llround(rp.det.last_ms * 1e6)), S.latency_ms, S.speed));
}

// A pad fed by changes, at its poll (`ns`): a stick hold that left its tolerance long enough ago ends (rh_take_idle: a still pad sends nothing).
void pad_idle(RecPad &rp, u64 ns)
{
    struct U { double lat; float speed; } u = { S.rec_take.latency_ms, S.rec_take.speed };
    auto song = [](void *up, f64 ms) -> f64 {
        const U *q = (const U *)up;
        return rh_take_song_ms(rh_clock_at(&S.clock, (u64)llround(ms * 1e6)), (f32)q->lat, q->speed);
    };
    if (rh_take_idle(S.rec && S.playing ? &S.rec_take : nullptr, &rp.det, (f64)ns / 1e6, song, &u)) pad_releases(rp);
}

// One sample of a pad (its time on SDL's clock) through its detector, its hits into the take (or the preview's judge).
void pad_sample(RecPad &rp, PadFrame p, u64 ns)
{
    RhLaneHit h[RH_LANES];
    const bool into = S.rec && S.playing;
    rp.det.judging = S.lv_on;   // (the preview judges stick holds with the play tolerance; recording keeps the recording one)
    const s32 n = rh_take_feed(into ? &S.rec_take : nullptr, &rp.det, &S.clock, p, ns, h);
    static const bool log = SDL_getenv("SM_RHS_LOG_CLOCK") != nullptr;
    pad_releases(rp);
    for (s32 k = 0; k < n; k++) {
        S.pad_hits++, S.last_hit_lane = h[k].lane, S.last_hit_tag = rp.tag, S.last_hit_ns = SDL_GetTicksNS();
        if (log) fprintf(stderr, "rhhit %s %s %.0f %s\n", rh_lane_name(h[k].lane), rp.tag.c_str(), h[k].ms * 1e6, rp.timing);   // (dev: each hit's instant)
        if (S.lv_on && S.playing && !S.lv_report) lv_press(h[k].lane, rh_take_song_ms(pos_at((u64)llround(h[k].ms * 1e6)), S.latency_ms, S.speed));
        if (S.cal.running && h[k].lane != TTL_STICK && h[k].lane != TTL_CSTICK) cal_tap((u64)llround(h[k].ms * 1e6));   // (a button: a tap at its sample)
    }
    if (into && n && S.rec_take.timing[0] && strcmp(S.rec_take.timing, rp.timing)) snprintf(S.rec_take.timing, sizeof S.rec_take.timing, "mixed");
}

void pad_frame()
{
    static RhStudioPad polled[kRecPads];
    static RhPadSample ev[512];
    s32 np = 0;
    const u64 now = SDL_GetTicksNS();
    if (dev_live) {   // (dev: the script's pad on the live clock, as slot 0: the real transport, the dummy driver's heard position)
        if (!S.rec && !dev_live_t0) rec_start(), dev_live_t0 = now;
        const u64 f = (now - dev_live_t0) * 60 / 1000000000ull;
        polled[0] = RhStudioPad{};
        polled[0].slot = 0, polled[0].pad = rh_script_at(dev_live, (u32)f), polled[0].ns = now;
        snprintf(polled[0].name, sizeof polled[0].name, "script"), snprintf(polled[0].tag, sizeof polled[0].tag, "script");
        np = 1;
        if (f > dev_live->ev[dev_live->n - 1].t + 60) {
            if (S.rec) pause_at(pos_now());
            SDL_Event q{};
            q.type = SDL_EVENT_QUIT;
            SDL_PushEvent(&q);
            free(dev_live), dev_live = nullptr;
            return;
        }
    } else if (S.env.pads)
        np = S.env.pads(S.env.match.user, polled, kRecPads);
    if (S.frame_prev_ns) S.frame_ms += (((double)now - (double)S.frame_prev_ns) / 1e6 - S.frame_ms) * 0.05;
    S.frame_prev_ns = now;
    bool seen[kRecPads] = {};
    bool start = false;
    S.npads = 0;
    for (s32 i = 0; i < np; i++) {
        const RhStudioPad &q = polled[i];
        if (q.slot < 0 || q.slot >= kRecPads) continue;
        RecPad &rp = S.pads[q.slot];
        seen[q.slot] = true, S.npads++;
        if (!rp.on || rp.name != q.name) {   // (newly connected, or another pad in the slot: its detector afresh)
            rp.on = true, rp.name = q.name, rp.stream = false, rp.ns = 0, rp.prev = PadFrame{};
            rh_detect_init(&rp.det, &S.stick);
        }
        rp.tag = q.tag;
        const char *tm = "frame", *label = dev_live ? "script, frame poll" : "frame poll";
        const s32 nev = !dev_live && S.env.pad_samples ? S.env.pad_samples(S.env.match.user, q.slot, ev, 512, &tm, &label) : -1;
        rp.timing = tm, rp.label = label;
        if (q.ns == rp.ns) continue;
        rp.ns = q.ns;
        start |= (q.pad.buttons & PAD_START) && !(rp.prev.buttons & PAD_START);
        rp.prev = q.pad;
        if ((nev >= 0) != rp.stream) {   // (its source changed: its detector afresh)
            rp.stream = nev >= 0;
            rh_detect_init(&rp.det, &S.stick);
            rp.det.changes = rp.stream;
        }
        if (nev >= 0) {
            if (!rp.det.primed) pad_sample(rp, q.pad, q.ns), rp.prime_ns = q.ns;   // (primed by the poll: what came before it is in it)
            for (s32 k = 0; k < nev; k++)
                if (ev[k].ns > rp.prime_ns) pad_sample(rp, ev[k].pad, ev[k].ns);
            pad_idle(rp, q.ns);
        } else
            pad_sample(rp, q.pad, q.ns);
    }
    for (int k = 0; k < kRecPads; k++)
        if (!seen[k]) S.pads[k].on = false;
    if (start && S.screen == 2 && !S.cal.open) {
        if (S.lv_on) lv_toggle();   // (the preview: Start pauses it, its report up; again resumes)
        else if (S.rec) pause_at(pos_now());
        else rec_start();
    }
}

// (dev, $SM_RHS_REC_SCRIPT: a take made offline from a pad script in PLAYER frames, 60 a second from the song's start, at `speed`: the
// detector over its frames, the clock at that speed, the latency field: what a recording of those inputs would keep)
void dev_take(float speed, const char *script)
{
    RhScript *sc = (RhScript *)calloc(1, sizeof *sc);
    if (!sc) return;
    rh_script_parse(sc, script);
    const u32 last = sc->n ? sc->ev[sc->n - 1].t + 120 : 0;
    RhDetect d;
    rh_detect_init(&d, &S.stick);
    RhTake t{};
    t.id = next_take_id(), t.speed = speed, t.latency_ms = S.latency_ms;
    take_date(t);
    // ($SM_RHS_REC_FROM=MS: the script's frame 0 at that song ms, as a recording started there; negative: in the lead-in, its hits kept)
    const char *fe = SDL_getenv("SM_RHS_REC_FROM");
    const double from = fe ? atof(fe) : 0.0;
    if (from < 0.0) t.min_ms = rh_take_song_ms(from, t.latency_ms, speed);
    struct Map { float speed, lat; double from; } map = { speed, t.latency_ms, from };
    auto song = [](void *u, f64 wall) -> f64 {
        const Map *m = (const Map *)u;
        return rh_take_song_ms(rh_take_clock(m->from, 0.0, m->speed, wall), m->lat, m->speed);
    };
    for (u32 f = 0; f <= last; f++) {   // (the take's holds too: rh_take_feed_at)
        RhLaneHit h[RH_LANES];
        rh_take_feed_at(&t, &d, rh_script_at(sc, f), f * 1000.0 / 60.0, song, &map, h);
    }
    rh_take_close_holds(&t, &d, song(&map, last * 1000.0 / 60.0));
    free(sc);
    take_store(t);
}

void notes_sort(std::vector<ENote> &v)
{
    std::sort(v.begin(), v.end(), [](const ENote &a, const ENote &b) { return a.ms < b.ms || (a.ms == b.ms && a.lane < b.lane); });
}

void notes_set(std::vector<ENote> nv, const char *what)
{
    S.nundo.push_back(NSnap{ S.cn, S.secs, {}, S.areas });
    if (S.nundo.size() > 300) S.nundo.erase(S.nundo.begin());
    S.nredo.clear();
    notes_sort(nv);
    S.cn = nv;
    S.notes_dirty = S.dirty = true;
    if (S.playing && S.screen == 2 && click_on()) click_make();   // (the note clicks follow the edit)
    say(what);
}

bool same_notes(const std::vector<ENote> &a, const std::vector<ENote> &b)
{
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); i++)
        if (a[i].ms != b[i].ms || a[i].lane != b[i].lane || a[i].hold != b[i].hold) return false;
    return true;
}

bool same_areas(const std::vector<RhContest> &a, const std::vector<RhContest> &b)
{
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); i++)
        if (a[i].start_ms != b[i].start_ms || a[i].end_ms != b[i].end_ms || a[i].finalize_ms != b[i].finalize_ms || a[i].blow_ms != b[i].blow_ms || a[i].ko != b[i].ko) return false;
    return true;
}

// The contest areas (research/ui/rhythm_fight.md §15) edited: one undo step with the notes, sorted by start, their ticks from their ms.
void areas_set(std::vector<RhContest> nv, const char *what, int sel = -1)
{
    S.nundo.push_back(NSnap{ S.cn, S.secs, {}, S.areas });
    if (S.nundo.size() > 300) S.nundo.erase(S.nundo.begin());
    S.nredo.clear();
    for (RhContest &a : nv)
        a.start = (s32)lround(a.start_ms * 0.06), a.end = (s32)lround(a.end_ms * 0.06), a.finalize = (s32)lround(a.finalize_ms * 0.06), a.blow = (s32)lround(a.blow_ms * 0.06);
    const RhContest keep = sel >= 0 && sel < (int)nv.size() ? nv[sel] : RhContest{};
    std::stable_sort(nv.begin(), nv.end(), [](const RhContest &x, const RhContest &y) { return x.start_ms < y.start_ms; });
    S.ar_sel = -1;
    for (size_t k = 0; sel >= 0 && k < nv.size(); k++)
        if (nv[k].start_ms == keep.start_ms && nv[k].blow_ms == keep.blow_ms) S.ar_sel = (int)k;
    S.areas = nv;
    S.areas_dirty = S.dirty = true;
    say(what);
}

// An area's problem for the studio: the chart's own rule (rh_contest_check: an error, or *warn when the blow comes sooner than
// RH_CONTEST_GAP_MS after the finalize point), or overlapping the one before it (an error). NULL: fine.
const char *area_problem(int i, bool *warn)
{
    *warn = false;
    const RhContest &a = S.areas[i];
    const char *e = rh_contest_check(&a, RH_CONTEST_GAP_MS, warn);
    if (e) return e;
    if (i > 0 && (a.start < S.areas[i - 1].end || a.blow <= S.areas[i - 1].blow)) return "it overlaps the area before it";
    if (a.end - a.start < 30) *warn = true;   // (under half a second: hardly a contest)
    return nullptr;
}

void areas_from_chart()
{
    S.areas.assign(S.chart->contest, S.chart->contest + S.chart->ncontest);
    S.areas_dirty = false;
    if (S.ar_sel >= (int)S.areas.size()) S.ar_sel = -1;
}

bool same_secs(const std::vector<Sect> &a, const std::vector<Sect> &b)
{
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); i++)
        if (a[i].a != b[i].a || a[i].b != b[i].b || a[i].text != b[i].text) return false;
    return true;
}

// (an undo step restores both; only what it changes is marked unsaved)
void notes_undo(bool undo)
{
    auto &from = undo ? S.nundo : S.nredo, &to = undo ? S.nredo : S.nundo;
    if (from.empty()) return;
    NSnap &b = from.back();
    NSnap now{ S.cn, S.secs, {}, S.areas };
    for (const rhedit::TakeSnap &ts : b.takes)   // (a shift's takes: as they are now, for the other direction; then given back theirs, rewritten)
        if (TakeRow *r = take_by_id(ts.id)) now.takes.push_back(rhedit::take_snap(r->t));
    to.push_back(std::move(now));
    if (!same_notes(b.cn, S.cn)) S.notes_dirty = S.dirty = true;
    if (!same_secs(b.secs, S.secs)) S.secs_dirty = true;
    if (!same_areas(b.areas, S.areas)) S.areas_dirty = S.dirty = true;
    int gone = 0;
    for (const rhedit::TakeSnap &ts : b.takes) {
        TakeRow *r = take_by_id(ts.id);
        if (!r || !rhedit::take_restore(&r->t, ts)) {
            gone++;
            continue;
        }
        r->sel.assign((size_t)r->t.n, 0);
        take_write(*r);
    }
    S.cn = std::move(b.cn), S.secs = std::move(b.secs), S.areas = std::move(b.areas);
    from.pop_back();
    if (S.ar_sel >= (int)S.areas.size()) S.ar_sel = -1;
    if (S.playing && S.screen == 2 && click_on()) click_make();
    if (gone) return say(std::string(undo ? "undo" : "redo") + " (" + std::to_string(gone) + " shifted take(s) deleted since: left out)", true);
    if (S.sec_sel >= (int)S.secs.size()) S.sec_sel = -1;
    say(undo ? "undo" : "redo");
}

// v plus a note (hold: its length, 0 a tap), unless one on its lane is within 1 ms
bool note_add_unique(std::vector<ENote> &v, double ms, int lane, double hold = 0.0)
{
    for (const ENote &e : v)
        if (e.lane == lane && fabs(e.ms - ms) < 1.0) return false;
    v.push_back(ENote{ ms, lane, true, rh_lane_holdable(lane) ? hold : 0.0, {} });
    return true;
}

// A take hit's hold as a chart note's: its length when it's held at least the hold threshold, else 0 (a tap).
double take_hold(const RhTakeNote &n) { return rh_lane_holdable(n.lane) && n.hold_ms >= (double)S.hold_min ? n.hold_ms : 0.0; }

// The D-pad padding on a row's notes (rh_notes_merge_dpad): D-pad notes closer than it to the one before are merged into it. Returns how many.
int merge_dpad(std::vector<ENote> &v) { return rhedit::merge_dpad(v, (double)S.stick.dpad_merge_ms, (double)S.hold_min); }

// " (N D-pad notes merged: closer than the 60 ms padding)" or ""
std::string merged_text(int m)
{
    if (!m) return "";
    char b[120];
    snprintf(b, sizeof b, " (%d D-pad note%s merged: closer than the %.0f ms D-pad padding)", m, m == 1 ? "" : "s", (double)S.stick.dpad_merge_ms);
    return b;
}

// Gapless stick holds (rh_notes_link): a linked stick hold ends on the next note of its lane, when that is within `tol` ms of its end (tol < 0:
// wherever it is: Combine's proposal, whose notes are means of the takes'). Picking from takes: within kLinkTol (the take file's rounding;
// the next hit picked too).
constexpr double kLinkTol = 1.0;
void link_holds(std::vector<ENote> &v, double tol)
{
    notes_sort(v);
    std::vector<RhTakeNote> t;
    std::vector<u8> lk;
    for (const ENote &e : v) t.push_back(RhTakeNote{ e.ms, (u8)e.lane, e.hold }), lk.push_back(e.linked);
    if (!rh_notes_link(t.data(), (s32)t.size(), lk.data(), tol)) return;
    for (size_t i = 0; i < v.size(); i++) v[i].hold = t[i].hold_ms;
}

// The proposal's holds decided again at the hold threshold (from each note's votes).
void proposal_holds()
{
    for (ENote &e : S.pn)
        if (!e.votes.empty()) e.hold = rh_hold_decide(e.votes.data(), (s32)e.votes.size(), (double)S.hold_min);
    link_holds(S.pn, -1.0);   // (gapless stick holds, as Combine made them)
}

std::string studio_cfg_path() { return S.user_dir + "/rhythm/studio.toml"; }

// The studio's own settings (<content folder>/rhythm/studio.toml): the hold threshold, the lead-in, the latency.
void studio_cfg_load()
{
    std::string t;
    S.hold_min = (float)RH_HOLD_MIN_MS;
    S.lead_ms = (float)RH_LEAD_MS;
    S.lat_in_file = false;
    if (!read_text(studio_cfg_path(), t)) return;
    S.lead_ms = (float)rh_lead_parse(t.c_str());
    if ((S.lat_in_file = rh_latency_parse(t.c_str(), &S.lat_file)) && !S.env.audio_offset_given) S.latency_ms = S.lat_file;   // (--audio-offset-ms wins)
    for (size_t at = 0; at < t.size();) {
        const size_t nl = t.find('\n', at);
        std::string ln = t.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
        at = nl == std::string::npos ? t.size() : nl + 1;
        float v;
        char w[24];
        if (sscanf(ln.c_str(), " hold_min_ms = %f", &v) == 1 && v > 0.0F) S.hold_min = v;
        if (sscanf(ln.c_str(), " wave_view = \"%23[a-z]\"", w) == 1) S.wave_view = !strcmp(w, "bands") ? 1 : !strcmp(w, "spectrogram") ? 2 : 0;
        if (sscanf(ln.c_str(), " wave_attacks = %23[a-z]", w) == 1) S.wave_attacks = strcmp(w, "false") != 0;
        if (sscanf(ln.c_str(), " scrub = %23[a-z]", w) == 1) S.scrub = strcmp(w, "false") != 0;
        if (sscanf(ln.c_str(), " note_clicks = %23[a-z]", w) == 1) S.note_click = strcmp(w, "false") != 0;
        if (sscanf(ln.c_str(), " fight_sound_gate = %23[a-z]", w) == 1) S.gate = strcmp(w, "false") != 0;
        if (sscanf(ln.c_str(), " fight_hit_sound = \"%23[a-z]\"", w) == 1)
            for (int m = 0; m < RF_SND_COUNT; m++)
                if (!strcmp(w, kFightModes[m])) S.fight_mode = m;
        if (sscanf(ln.c_str(), " fight_snap_hits = %23[a-z]", w) == 1) S.fight_snap = strcmp(w, "true") == 0;
        if (sscanf(ln.c_str(), " fight_gate_before_ms = %f", &v) == 1) S.gate_pre = std::max(0.0F, std::min(1000.0F, v));
        if (sscanf(ln.c_str(), " fight_gate_after_ms = %f", &v) == 1) S.gate_post = std::max(0.0F, std::min(2000.0F, v));
        if (sscanf(ln.c_str(), " fight_gate_outside_db = %f", &v) == 1) S.gate_out = std::max(RHS_GATE_MUTE_DB, std::min(0.0F, v));
    }
}

void studio_cfg_save()
{
    char b[2000], lat[200] = "";
    if (S.lat_in_file)
        snprintf(lat, sizeof lat, "latency_ms = %.0f   # the output's latency taken off every hit (the latency field, Calibrate...; the rhythm mode too)\n", (double)S.lat_file);
    static const char *const kView[] = { "classic", "bands", "spectrogram" };
    snprintf(b, sizeof b, "# The rhythm studio's settings (FRONTEND.md \"The rhythm studio\").\nhold_min_ms = %.0f   # a take hit held this long becomes a hold note\n"
                          "lead_in_ms = %.0f   # play / record / preview from 0:00 start this long before it (the rhythm mode too)\n%s"
                          "wave_view = \"%s\"   # the waveform's view on Beats and Takes: classic, bands or spectrogram\n"
                          "wave_attacks = %s   # each band's attacks drawn over the bands and spectrogram views\n"
                          "scrub = %s   # paused, dragging the playhead plays a grain of the song there\n"
                          "note_clicks = %s   # the takes screen: a tap sound on every chart note while the song plays\n"
                          "fight_sound_gate = %s   # the preview's fight: only the game sounds starting around a target at full level\n"
                          "fight_gate_before_ms = %.0f   # ...from this long before a target\n"
                          "fight_gate_after_ms = %.0f   # ...to this long after it\n"
                          "fight_gate_outside_db = %.0f   # ...the other sounds' level (%.0f: muted)\n"
                          "fight_snap_hits = %s   # the preview's fight: each hit sound's peak snapped onto its note\n"
                          "fight_hit_sound = \"%s\"   # the preview's fight's game sound: blob (one compact hit sound on each note, the rest muted), gate, all or burst\n",
             (double)S.hold_min, (double)S.lead_ms, lat, kView[std::max(0, std::min(2, S.wave_view))], S.wave_attacks ? "true" : "false",
             S.scrub ? "true" : "false", S.note_click ? "true" : "false", S.gate ? "true" : "false", (double)S.gate_pre, (double)S.gate_post,
             (double)S.gate_out, (double)RHS_GATE_MUTE_DB, S.fight_snap ? "true" : "false", kFightModes[std::max(0, std::min(RF_SND_COUNT - 1, S.fight_mode))]);
    mkdir((S.user_dir + "/rhythm").c_str(), 0755);
    write_text(studio_cfg_path(), b);
}

// --- the latency calibration (rhythm_take.h "latency calibration"; the player's "have an option that plays a metronome and lets me tap on
// my controller to see how many ms of audio delay there is, so I can shift my takes that amount") ---------------------------------------
// The metronome is played AS the song (app_audio_rhythm_song: its clicks in the song's own samples, at known song ms), so the heard clock
// is the transport's own (app_audio_rhythm_clock: the render position less the output queue) and a tap is timed exactly as a take's hit
// (a pad's sample time, a key's event time, on that clock: rh_clock_at), with no latency taken off. Its median offset from the clicks at
// 1x is what the latency field means: "Use N ms" sets it (and studio.toml).
constexpr double kCalFirstMs = 1000.0;   // the first click's song ms
constexpr int kCalCountIn = 4;           // count-in clicks (a lower tone; taps on them ignored)
constexpr int kCalSpare = 16;            // clicks past `want` (for missed or ignored ones)

void cal_stop(const char *why)
{
    if (!S.cal.running) return;
    S.cal.running = false;
    S.cal.end = why;
    stop_audio();
    RhCalibResult r;
    if (rh_calib_result(&S.cal.c, &r))
        fprintf(stderr, "rhythm studio: calibration %s: %d taps (%d outliers, %d ignored), median %+.1f ms, mean %+.1f, sd %.1f, MAD %.1f\n", why, r.n,
                r.outliers, S.cal.c.ignored, r.median, r.mean, r.sd, r.mad);
}

void cal_start()
{
    if (S.rec || S.lv_on) return say("stop recording / the preview first", true);
    if (!S.env.audio) return say("no audio output: no metronome to tap to", true);
    if (S.playing) pause_at(pos_now());
    const double beat = 60000.0 / std::max(40.0F, std::min(200.0F, S.cal.bpm));
    const int nclick = kCalCountIn + S.cal.want + kCalSpare;
    S.cal.pcm.assign(rh_calib_metronome_frames(AU_RATE, kCalFirstMs, beat, nclick), 0);
    const u32 n = rh_calib_metronome(S.cal.pcm.data(), (u32)S.cal.pcm.size(), AU_RATE, kCalFirstMs, beat, nclick, kCalCountIn);
    rh_calib_init(&S.cal.c, kCalFirstMs, beat, kCalCountIn, S.cal.want);
    app_audio_rhythm_song(S.env.audio, S.cal.pcm.data(), n, AU_RATE, 1, 0.0, 1.0F);   // (at 1x: the latency is ms of the player's time)
    rh_clock_start(&S.cal.clock, 0.0, SDL_GetTicksNS(), 1.0F);
    S.cal.running = true, S.cal.end.clear(), S.cal.last_tap_ns = 0;
    det_reset();   // (the pads' detectors afresh: nothing held from before counts)
}

// Once a frame: the metronome's heard position read with SDL's time (as clock_frame); its end, or enough taps, stops it.
void cal_frame()
{
    if (!S.cal.running) return;
    f64 h;
    if (S.playing) {   // (the transport took the output: the clock is no longer the metronome's; the song plays on)
        S.cal.running = false, S.cal.end = "the song played";
        return;
    }
    if (!app_audio_rhythm_clock(S.env.audio, &h)) return cal_stop("the metronome ended");
    const u64 now = SDL_GetTicksNS();
    rh_clock_observe(&S.cal.clock, h * 1000.0, now);
    static const char *live = SDL_getenv("SM_RHS_CAL_LIVE");   // (dev: "OFF": a tapper OFF ms after each click on the heard clock, then quit)
    if (live) {
        static int next = 0;
        const double click = kCalFirstMs + next * S.cal.c.beat_ms, at = click + atof(live);
        const RhClock &c = S.cal.clock;   // (the wall instant the clock's line reaches it: tapped once that has passed)
        const double t = c.n >= RH_CLOCK_MIN ? c.tm + (at - c.hm) / std::max(0.5, c.rate) : -1.0;
        const u64 ns = c.ns0 + (u64)llround(std::max(0.0, t) * 1e6);
        if (t >= 0.0 && ns <= now) cal_tap(ns), next++;
    }
    if (rh_calib_done(&S.cal.c)) {
        cal_stop("done");
        if (live) {
            SDL_Event q{};
            q.type = SDL_EVENT_QUIT;
            SDL_PushEvent(&q);
        }
    }
}

// A tap at `ns` (SDL's clock: a pad sample's or a key event's time).
void cal_tap(u64 ns)
{
    if (!S.cal.running) return;
    const double ms = rh_take_song_ms(rh_clock_at(&S.cal.clock, ns), 0.0F, 1.0F);   // (the heard clock at the tap; nothing taken off)
    double off = 0.0;
    S.cal.last_kept = rh_calib_tap(&S.cal.c, ms, &off, nullptr) == 1;
    S.cal.last_off = S.cal.last_kept ? off : ms - (kCalFirstMs + std::floor((ms - kCalFirstMs) / S.cal.c.beat_ms + 0.5) * S.cal.c.beat_ms);
    S.cal.last_tap_ns = SDL_GetTicksNS();
    static const bool log = SDL_getenv("SM_RHS_LOG_CLOCK") != nullptr;
    if (log) fprintf(stderr, "rhcal tap %.0f song %.2f off %+.2f %s\n", (double)ns, ms, S.cal.last_off, S.cal.last_kept ? "kept" : "ignored");
}

void cal_use(double ms)
{
    S.latency_ms = (float)std::max((double)RH_LATENCY_MIN_MS, std::min((double)RH_LATENCY_MAX_MS, std::round(ms)));
    S.lat_file = S.latency_ms, S.lat_in_file = true;
    studio_cfg_save();
    char m[300];
    snprintf(m, sizeof m, "latency %.0f ms (calibrated), saved in rhythm/studio.toml: new takes use it; takes recorded at another latency: Takes > \"Shift takes...\"",
             (double)S.latency_ms);
    say(m);
}

void cal_window()
{
    if (!S.cal.open) return;
    const ImGuiIO &io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5F, io.DisplaySize.y * 0.42F), ImGuiCond_Appearing, ImVec2(0.5F, 0.5F));
    ImGui::SetNextWindowSize(ImVec2(600, 0), ImGuiCond_Always);
    if (S.cal.focus) ImGui::SetNextWindowFocus(), S.cal.focus = false;
    ImGui::SetNextWindowBgAlpha(1.0F);
    bool open = true;
    if (!ImGui::Begin("Latency calibration", &open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoResize)) {
        ImGui::End();
        if (!open) cal_stop("closed"), S.cal.open = false;
        return;
    }
    ImGui::TextWrapped("A metronome plays: %d low count-in clicks, then high ones. Tap any button on your pad (or Space) on each HIGH click, "
                       "as you would play. Each tap is timed the way a take's hits are; how late it lands on the click is the latency.", kCalCountIn);
    ImGui::Spacing();
    ImGui::BeginDisabled(S.cal.running);
    ImGui::SetNextItemWidth(150);
    ImGui::SliderFloat("##calbpm", &S.cal.bpm, 60.0F, 160.0F, "%.0f BPM");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(150);
    ImGui::SliderInt("##calwant", &S.cal.want, 8, 64, "%d taps");
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button(S.cal.running ? "Stop" : S.cal.c.n ? "Start again" : "Start", ImVec2(110, 0))) {
        if (S.cal.running) cal_stop("stopped");
        else cal_start();
    }
    // the beat lamp (the heard clock against the clicks) and the state
    const double beat = S.cal.c.beat_ms > 1.0 ? S.cal.c.beat_ms : 60000.0 / S.cal.bpm;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float r = 11.0F;
        ImU32 col = IM_COL32(60, 64, 80, 255);
        char state[160];
        if (S.cal.running) {
            const double pos = rh_clock_at(&S.cal.clock, SDL_GetTicksNS()), b = (pos - kCalFirstMs) / beat;
            const int k = (int)std::floor(b);
            const double ph = b - k;
            if (k >= 0 && ph < 0.18) col = k < kCalCountIn ? IM_COL32(150, 150, 190, 255) : IM_COL32(90, 230, 120, 255);
            if (k < kCalCountIn) snprintf(state, sizeof state, "count-in %d ...", std::max(1, kCalCountIn - std::max(k, -1)));
            else snprintf(state, sizeof state, "tap on the high clicks: %d of %d", (int)S.cal.c.n, (int)S.cal.c.want);
        } else
            snprintf(state, sizeof state, "%s", S.cal.end.empty() ? "press Start (or Space)" : ("stopped: " + S.cal.end).c_str());
        dl->AddCircleFilled(ImVec2(p.x + r + 2.0F, p.y + r + 2.0F), r, col);
        const bool flash = S.cal.last_tap_ns && SDL_GetTicksNS() - S.cal.last_tap_ns < 150000000ull;
        dl->AddCircle(ImVec2(p.x + r + 2.0F, p.y + r + 2.0F), r + 3.0F, flash ? IM_COL32(255, 255, 255, 255) : IM_COL32(90, 95, 115, 255), 0, 2.0F);
        ImGui::Dummy(ImVec2(2.0F * r + 10.0F, 2.0F * r + 4.0F));
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(state);
        if (S.cal.last_tap_ns) {
            ImGui::SameLine(0, 18);
            if (S.cal.last_kept) ImGui::Text("last tap %+.0f ms", S.cal.last_off);
            else ImGui::TextDisabled("last tap ignored (count-in, or that click already tapped)");
        }
    }
    // the estimate
    RhCalibResult r;
    const bool have = rh_calib_result(&S.cal.c, &r);
    if (have) {
        ImGui::Text("taps %d   (outliers %d, ignored %d)", r.n, r.outliers, (int)S.cal.c.ignored);
        ImGui::Text("median %+.1f ms   mean %+.1f ms   spread: sd %.1f ms, MAD %.1f ms", r.median, r.mean, r.sd, r.mad);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("+ late: the sound reaches you after the song clock says it plays. Outliers (further than %.0f ms from the median: "
                              "3 x 1.4826 x MAD, at least 15) are left out of the median and mean.", r.band);
    } else
        ImGui::TextDisabled("taps %d   (the estimate from 3 taps)", (int)S.cal.c.n);
    // the strip: each tap's offset (x, -150..+150 ms; beyond: at the edge), oldest at the top; the band, the median, the click (0)
    {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float W = ImGui::GetContentRegionAvail().x, H = 96.0F, range = 150.0F;
        auto X = [&](double ms) { return p.x + W * 0.5F + (float)(std::max(-(double)range, std::min((double)range, ms)) / range) * W * 0.5F; };
        dl->AddRectFilled(p, ImVec2(p.x + W, p.y + H), IM_COL32(22, 24, 32, 255));
        for (int t = -150; t <= 150; t += 50) {
            dl->AddLine(ImVec2(X(t), p.y), ImVec2(X(t), p.y + H), t ? IM_COL32(50, 54, 68, 255) : IM_COL32(230, 230, 240, 200), t ? 1.0F : 2.0F);
            char lb[16];
            snprintf(lb, sizeof lb, t ? "%+d" : "click", t);
            dl->AddText(ImVec2(X(t) + 3.0F, p.y + H - 15.0F), IM_COL32(130, 135, 155, 255), lb);
        }
        if (have) {
            dl->AddRectFilled(ImVec2(X(r.median - r.band), p.y), ImVec2(X(r.median + r.band), p.y + H), IM_COL32(90, 150, 255, 30));
            dl->AddLine(ImVec2(X(r.median), p.y), ImVec2(X(r.median), p.y + H), IM_COL32(90, 200, 255, 255), 2.0F);
        }
        const int rows = std::max(S.cal.want, (int)S.cal.c.n);
        for (int i = 0; i < S.cal.c.n; i++) {
            const double o = S.cal.c.off[i];
            const float y = p.y + 4.0F + (H - 22.0F) * (rows > 1 ? (float)i / (float)(rows - 1) : 0.0F);
            const bool out = have && rh_calib_outlier(&S.cal.c, i);
            const ImU32 c = out ? IM_COL32(255, 90, 80, 255) : off_col(have ? (float)(o - r.median) : 0.0F, 255);
            dl->AddLine(ImVec2(X(o), y - 3.0F), ImVec2(X(o), y + 3.0F), c, 3.0F);
        }
        ImGui::Dummy(ImVec2(W, H));
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("a tap a row (the first at the top), at its offset from its click: right of the white line late, left early; "
                              "the blue line the median, the band the taps it keeps (red: outliers)");
    }
    // use it
    ImGui::Text("the latency field now: %.0f ms", (double)S.latency_ms);
    ImGui::SameLine(0, 18);
    ImGui::BeginDisabled(!have || S.cal.running);
    char ub[48];
    snprintf(ub, sizeof ub, "Use %.0f ms", have ? std::round(r.median) : 0.0);
    if (ImGui::Button(ub)) cal_use(r.median);
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("sets the latency field (taken off every hit of new takes, the preview and the rhythm mode) and saves it in rhythm/studio.toml");
    ImGui::SameLine();
    if (ImGui::Button("Close")) open = false;
    ImGui::TextDisabled("takes already recorded at another latency: \"Shift takes...\" on the Takes screen moves them by the difference");
    ImGui::End();
    if (!open) cal_stop("closed"), S.cal.open = false;
}

void cal_open()
{
    S.cal.open = S.cal.focus = true;
}

// The latency field and its "Calibrate..." (the Beats and Takes toolbars): edited by hand it's saved in studio.toml when let go.
void latency_field(const char *tip)
{
    ImGui::SetNextItemWidth(70);
    ImGui::BeginDisabled(S.rec);
    ImGui::DragFloat("latency ms", &S.latency_ms, 0.5F, RH_LATENCY_MIN_MS, RH_LATENCY_MAX_MS, "%.0f");
    if (ImGui::IsItemDeactivatedAfterEdit()) S.lat_file = S.latency_ms, S.lat_in_file = true, studio_cfg_save();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s; saved in rhythm/studio.toml", tip);
    ImGui::SameLine();
    ImGui::BeginDisabled(S.lv_on);
    if (ImGui::Button("Calibrate...")) cal_open();
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("measure the latency: a metronome plays and you tap any pad button on its clicks; then \"Use N ms\" sets the field");
}

// --- shifting takes (rhstudio_edit.h take_shift): a take recorded at another latency moved by the difference, one undo step --------------
TakeRow *take_by_id(int id)
{
    for (TakeRow &r : S.takes)
        if ((int)r.t.id == id) return &r;
    return nullptr;
}

bool take_write(const TakeRow &r)
{
    char *txt = rh_take_text(&r.t);
    const bool ok = txt && write_text(r.file, txt);
    free(txt);
    if (!ok) say("take " + std::to_string((int)r.t.id) + ": CAN'T WRITE " + r.file, true);
    return ok;
}

// The takes "Shift takes..." moves: the ones it opened with, or all of them.
std::vector<TakeRow *> shift_targets()
{
    std::vector<TakeRow *> v;
    if (S.shift_scope == 1)
        for (TakeRow &r : S.takes) v.push_back(&r);
    else
        for (int id : S.shift_ids)
            if (TakeRow *r = take_by_id(id)) v.push_back(r);
    return v;
}

double shift_of(const TakeRow &r)
{
    return S.shift_mode == 0 ? rhedit::latency_shift_ms(r.t.latency_ms, r.t.speed, S.shift_lat) : (double)S.shift_ms;
}

// "N ms earlier" / "N ms later" / "not moved"
std::string shift_words(double d)
{
    char b[64];
    if (std::fabs(d) < 0.05) return "not moved";
    snprintf(b, sizeof b, "%.1f ms %s", std::fabs(d), d < 0.0 ? "earlier" : "later");
    return b;
}

// The dialog opened on the selected takes (any note selected), else on every take; to the latency field's value.
void shift_open(int only_id)
{
    S.shift_ids.clear();
    if (only_id >= 0) S.shift_ids.push_back(only_id);
    else
        for (const TakeRow &r : S.takes)
            if (std::find(r.sel.begin(), r.sel.end(), 1) != r.sel.end()) S.shift_ids.push_back((int)r.t.id);
    S.shift_scope = S.shift_ids.empty() ? 1 : 0;
    S.shift_mode = 0, S.shift_lat = S.latency_ms;
    const std::vector<TakeRow *> v = shift_targets();
    S.shift_ms = v.empty() ? 0.0F : (float)rhedit::latency_shift_ms(v[0]->t.latency_ms, v[0]->t.speed, S.latency_ms);
    S.shift_req = true;
}

void shift_apply()
{
    const std::vector<TakeRow *> v = shift_targets();
    if (v.empty()) return say("no takes to shift");
    NSnap snap{ S.cn, S.secs, {}, S.areas };
    for (const TakeRow *r : v) snap.takes.push_back(rhedit::take_snap(r->t));
    S.nundo.push_back(std::move(snap));
    if (S.nundo.size() > 300) S.nundo.erase(S.nundo.begin());
    S.nredo.clear();
    int moved = 0, bad = 0;
    std::string first;
    for (TakeRow *r : v) {
        const double d = shift_of(*r);
        const float lat0 = r->t.latency_ms;
        if (std::fabs(d) < 1e-9) continue;
        rhedit::take_shift(&r->t, d);
        bad += !take_write(*r);
        moved++;
        if (first.empty()) {
            char b[160];
            snprintf(b, sizeof b, "take %d %s (latency %.0f -> %.0f ms)", (int)r->t.id, shift_words(d).c_str(), (double)lat0, (double)r->t.latency_ms);
            first = b;
        }
    }
    char m[400];
    if (!moved) snprintf(m, sizeof m, "no take moved (already at that latency)");
    else if (moved == 1) snprintf(m, sizeof m, "%s, saved; ctrl+Z undoes it", first.c_str());
    else snprintf(m, sizeof m, "%d takes shifted (%s, ...), saved; ctrl+Z undoes it", moved, first.c_str());
    if (!bad) say(m);
    fprintf(stderr, "rhythm studio: %s\n", m);
}

void shift_dialog()
{
    if (S.shift_req) ImGui::OpenPopup("Shift takes"), S.shift_req = false;
    ImGui::SetNextWindowSize(ImVec2(560, 0), ImGuiCond_Appearing);
    ImGui::SetNextWindowBgAlpha(1.0F);
    if (!ImGui::BeginPopupModal("Shift takes", nullptr, ImGuiWindowFlags_NoSavedSettings)) return;
    ImGui::TextWrapped("Moves a take's hits in time and sets the latency it counts as recorded with, so it isn't applied twice. "
                       "A take's hits had its latency taken off (x its speed): re-timed to latency L, each moves by -(L - its latency) x its speed.");
    std::string ids;
    for (int id : S.shift_ids) ids += (ids.empty() ? "" : ", ") + std::to_string(id);
    ImGui::BeginDisabled(S.shift_ids.empty());
    ImGui::RadioButton(S.shift_ids.empty() ? "the selected takes (none selected)" : ("the selected take" + std::string(S.shift_ids.size() > 1 ? "s " : " ") + ids).c_str(),
                       &S.shift_scope, 0);
    ImGui::EndDisabled();
    ImGui::SameLine();
    char all[64];
    snprintf(all, sizeof all, "all %d takes of this chart", (int)S.takes.size());
    ImGui::RadioButton(all, &S.shift_scope, 1);
    ImGui::RadioButton("re-time to latency", &S.shift_mode, 0);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(90);
    ImGui::BeginDisabled(S.shift_mode != 0);
    ImGui::DragFloat("ms##shiftlat", &S.shift_lat, 0.5F, RH_LATENCY_MIN_MS, RH_LATENCY_MAX_MS, "%.0f");
    ImGui::SameLine();
    if (ImGui::SmallButton("the field's")) S.shift_lat = S.latency_ms;
    ImGui::EndDisabled();
    ImGui::RadioButton("move by", &S.shift_mode, 1);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(90);
    ImGui::BeginDisabled(S.shift_mode != 1);
    ImGui::DragFloat("ms (+ later, - earlier)##shiftms", &S.shift_ms, 0.5F, -1000.0F, 1000.0F, "%.1f");
    ImGui::EndDisabled();
    ImGui::Separator();
    const std::vector<TakeRow *> v = shift_targets();
    ImGui::BeginChild("##shiftlist", ImVec2(0, std::min(160.0F, 20.0F + 18.0F * (float)v.size())), ImGuiChildFlags_Borders);
    for (const TakeRow *r : v) {
        const double d = shift_of(*r);
        const double nl = (double)r->t.latency_ms - d / (r->t.speed > 0.0F ? (double)r->t.speed : 1.0);
        ImGui::Text("take %-3d %.2fx  latency %4.0f -> %4.0f ms:  %s", (int)r->t.id, (double)r->t.speed, (double)r->t.latency_ms, nl, shift_words(d).c_str());
    }
    if (v.empty()) ImGui::TextDisabled("no takes");
    ImGui::EndChild();
    ImGui::BeginDisabled(v.empty());
    if (ImGui::Button("Shift", ImVec2(110, 0))) shift_apply(), ImGui::CloseCurrentPopup();
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::SameLine();
    ImGui::TextDisabled("one undo step (ctrl+Z); the take files are rewritten");
    ImGui::EndPopup();
}

void clear_sel()
{
    for (ENote &e : S.cn) e.sel = false;
    for (ENote &e : S.pn) e.sel = false;
    for (TakeRow &r : S.takes) std::fill(r.sel.begin(), r.sel.end(), 0);
}

int count_sel()
{
    int n = 0;
    for (const ENote &e : S.cn) n += e.sel;
    for (const ENote &e : S.pn) n += e.sel;
    for (const TakeRow &r : S.takes)
        for (char s : r.sel) n += s != 0;
    return n;
}

void propose()
{
    std::vector<const RhTake *> v;
    for (const TakeRow &r : S.takes)
        if (r.use) v.push_back(&r.t);
    if (v.empty()) return say("no takes ticked to combine", true);
    std::vector<RhTakeNote> out(RH_NOTES);
    std::vector<RhCombineVotes> votes(RH_NOTES);
    const RhCombineCfg cfg = { std::max(1, S.comb_n), (double)S.comb_w, S.comb_div, (double)S.hold_min };
    const s32 n = rh_combine_votes(v.data(), (s32)v.size(), &cfg, S.beats.data(), (s32)S.beats.size(), out.data(), votes.data(), (s32)out.size());
    S.pn.clear();
    int holds = 0;
    for (s32 i = 0; i < n; i++) {
        S.pn.push_back(ENote{ out[i].ms, out[i].lane, false, out[i].hold_ms, std::vector<float>(votes[i].hold, votes[i].hold + votes[i].n),
                              votes[i].linked * 2 > votes[i].n });
        holds += out[i].hold_ms > 0.0;
    }
    const int merged = merge_dpad(S.pn);
    char m[320];
    snprintf(m, sizeof m, "proposal: %d notes (%d holds) that %d of the %d takes agree on within %.0f ms%s: accept all, or select some and accept (Enter)%s",
             (int)S.pn.size(), holds, std::max(1, S.comb_n), (int)v.size(), (double)S.comb_w, S.comb_div ? " (snapped to the grid)" : "", merged_text(merged).c_str());
    say(m);
}

// "N notes before 0:00 left out ...": hits recorded in the lead-in aren't picked into the chart (FRONTEND.md "Lead-in": chart notes start at 0).
std::string early_text(int n)
{
    char b[160];
    snprintf(b, sizeof b, "%d note%s before 0:00 left out (a chart's notes start at 0:00; the lead-in is only for playing in)", n, n == 1 ? "" : "s");
    return b;
}

// The proposal's selected notes (none selected: all of them) into the chart.
void accept_proposal()
{
    bool any = false;
    for (const ENote &e : S.pn) any = any || e.sel;
    std::vector<ENote> nv = S.cn, left;
    for (ENote &e : nv) e.sel = false;
    int added = 0, early = 0;
    for (const ENote &e : S.pn) {
        if (any && !e.sel) {
            left.push_back(e);
            continue;
        }
        if (e.ms < 0.0) early++;   // (in the lead-in: a chart's notes start at 0:00)
        else if (note_add_unique(nv, e.ms, e.lane, e.hold)) added++, nv.back().linked = e.linked;
    }
    S.pn = left;
    link_holds(nv, kLinkTol);
    const int merged = merge_dpad(nv);
    char m[300];
    snprintf(m, sizeof m, "%d proposed notes into the chart%s%s", added, merged_text(merged).c_str(), early ? ("; " + early_text(early)).c_str() : "");
    notes_set(nv, m);
}

// The takes' (and the proposal's) selected notes into the chart (Enter).
void add_selected()
{
    std::vector<ENote> nv = S.cn, left;
    for (ENote &e : nv) e.sel = false;
    int added = 0, seen = 0, early = 0;
    for (TakeRow &r : S.takes)
        for (s32 i = 0; i < r.t.n; i++)
            if (r.sel[(size_t)i]) {
                seen++, r.sel[(size_t)i] = 0;
                if (r.t.note[i].ms < 0.0) early++;   // (a hit in the lead-in: a chart's notes start at 0:00)
                else if (note_add_unique(nv, r.t.note[i].ms, r.t.note[i].lane, take_hold(r.t.note[i]))) added++, nv.back().linked = rh_take_linked(&r.t, i);
            }
    for (const ENote &e : S.pn) {
        if (!e.sel) left.push_back(e);
        else if (seen++, e.ms < 0.0) early++;
        else if (note_add_unique(nv, e.ms, e.lane, e.hold)) added++, nv.back().linked = e.linked;
    }
    if (!seen) return say("select notes in the takes (or the proposal) first", true);
    if (early && early == seen) return say(early_text(early).c_str(), true);
    S.pn = left;
    link_holds(nv, kLinkTol);
    int holds = 0;
    for (const ENote &e : nv) holds += e.sel && e.hold > 0.0;
    const int merged = merge_dpad(nv);
    char m[240];
    snprintf(m, sizeof m, "%d notes into the chart (%d holds; %d already there)%s%s", added, holds, seen - early - added, merged_text(merged).c_str(),
             early ? ("; " + early_text(early)).c_str() : "");
    notes_set(nv, m);
}

void delete_selected()
{
    std::vector<ENote> nv;
    int del = 0;
    for (const ENote &e : S.cn)
        if (e.sel) del++;
        else nv.push_back(e);
    S.pn.erase(std::remove_if(S.pn.begin(), S.pn.end(), [](const ENote &e) { return e.sel; }), S.pn.end());
    if (del) {
        char m[64];
        snprintf(m, sizeof m, "%d chart notes deleted", del);
        notes_set(nv, m);
    }
}

void move_selected(double d, const char *what)
{
    bool any = false;
    std::vector<ENote> nv = S.cn;
    for (ENote &e : nv)
        if (e.sel) e.ms = std::max(0.0, e.ms + d), any = true;
    for (ENote &e : S.pn)
        if (e.sel) e.ms = std::max(0.0, e.ms + d);
    notes_sort(S.pn);
    if (any) notes_set(nv, what);
}

void snap_selected()
{
    if (S.comb_div <= 0 || S.beats.size() < 2) return say("pick a grid (and tap a beat map) first", true);
    std::vector<ENote> nv = S.cn;
    bool any = false;
    for (ENote &e : nv)
        if (e.sel) e.ms = rh_grid_snap(S.beats.data(), (s32)S.beats.size(), S.comb_div, e.ms), any = true;
    for (ENote &e : S.pn)
        if (e.sel) e.ms = rh_grid_snap(S.beats.data(), (s32)S.beats.size(), S.comb_div, e.ms);
    if (any) notes_set(nv, "selected notes snapped to the grid");
}

// The selected chart (and proposal) notes: taps become holds (the hold threshold long), holds taps (H). The stick lanes stay taps.
void toggle_hold_selected()
{
    std::vector<ENote> nv = S.cn;
    int to_hold = 0, to_tap = 0;
    for (ENote &e : nv)
        if (e.sel && rh_lane_holdable(e.lane)) (e.hold > 0.0 ? to_tap : to_hold)++, e.hold = e.hold > 0.0 ? 0.0 : (double)S.hold_min;
    for (ENote &e : S.pn)
        if (e.sel && rh_lane_holdable(e.lane)) e.hold = e.hold > 0.0 ? 0.0 : (double)S.hold_min, e.votes.clear();
    if (!to_hold && !to_tap) return say("select chart notes on a press lane (not the sticks) to make them holds or taps", true);
    char m[120];
    snprintf(m, sizeof m, "%d notes made holds, %d made taps (drag a hold's end to set its length)", to_hold, to_tap);
    notes_set(nv, m);
}

// --- copy / paste into the chart (rhstudio_edit.h) ------------------------------------------------------------------------------------
// The selected notes as chart notes: the chart's and the proposal's as they are, a take's as "Add to chart" would make them (take_hold).
// The counts of each in *nc, *np, *nt.
std::vector<ENote> selected_notes(int *nc, int *np, int *nt)
{
    std::vector<ENote> v;
    *nc = *np = *nt = 0;
    for (const ENote &e : S.cn)
        if (e.sel) v.push_back(e), ++*nc;
    for (const ENote &e : S.pn)
        if (e.sel) v.push_back(e), v.back().votes.clear(), ++*np;
    for (const TakeRow &r : S.takes)
        for (s32 i = 0; i < r.t.n; i++)
            if (r.sel[(size_t)i]) v.push_back(ENote{ r.t.note[i].ms, r.t.note[i].lane, true, take_hold(r.t.note[i]), {}, rh_take_linked(&r.t, i) }), ++*nt;
    return v;
}

// ctrl/cmd + C (cut: X): the selected notes (chart, proposal and takes alike) onto the clipboard; cut deletes the chart's and the
// proposal's (a take's notes stay: takes are recordings).
void copy_selected(bool cut)
{
    int nc, np, nt;
    std::vector<ENote> v = selected_notes(&nc, &np, &nt);
    if (v.empty()) return say(cut ? "select chart notes to cut" : "select notes to copy (the chart's, the proposal's or a take's)", true);
    cut = cut && (nc || np);
    double t0 = v.front().ms;
    for (const ENote &e : v) t0 = std::min(t0, e.ms);
    S.clip = rhedit::clip_from(v), S.clip_ms0 = t0;
    char m[220];
    snprintf(m, sizeof m, "%d notes %s (%d chart, %d proposal, %d take): ctrl+V pastes them where you click", (int)S.clip.size(), cut ? "cut" : "copied", nc, np, nt);
    if (cut && (nc || np)) delete_selected();
    say(m);
}

// The clipboard into the chart with its first note at first_at (one undo step): see rhedit::paste.
void paste_clip(double first_at, const std::vector<ENote> &clip, const char *what)
{
    if (clip.empty()) return say("nothing copied: select notes and ctrl+C first", true);
    std::vector<ENote> nv = S.cn;
    for (ENote &e : S.pn) e.sel = false;
    for (TakeRow &r : S.takes) std::fill(r.sel.begin(), r.sel.end(), 0);
    const rhedit::PasteResult pr = rhedit::paste(nv, clip, first_at, (double)S.stick.dpad_merge_ms, (double)S.hold_min);
    S.paste_mode = false, S.paste_t = (double)SDL_GetTicks() / 1000.0, S.sec_sel = -1;
    char m[320];
    snprintf(m, sizeof m, "%s: %d notes at %s (%d replaced%s)%s: the selection (arrows nudge, drag moves)", what, pr.pasted, fmt_ms(first_at).c_str(),
             pr.replaced, pr.dropped ? (", " + std::to_string(pr.dropped) + " before 0:00 left out").c_str() : "", merged_text(pr.merged).c_str());
    if (pr.pasted) notes_set(nv, m);
    else say(m, true);
}

// "Paste at offset...": the clipboard moved from where it was copied by `off` (beats along the beat map, or ms).
void paste_offset(double off, bool beats)
{
    if (S.clip.empty()) return say("nothing copied: select notes and ctrl+C first", true);
    const double d = beats ? rhedit::beats_offset(S.clip_ms0, off, S.beats.data(), (int)S.beats.size()) : off;
    char w[96];
    snprintf(w, sizeof w, "pasted %+g %s from the copy", off, beats ? "beats" : "ms");
    paste_clip(S.clip_ms0 + d, S.clip, w);
}

// ctrl/cmd + D: the selected notes into the chart again right after themselves, on the beat after the last one at the first's phase
// (rhedit::dup_offset); the clipboard is left as it is.
void duplicate_selected()
{
    int nc, np, nt;
    const std::vector<ENote> v = selected_notes(&nc, &np, &nt);
    if (v.empty()) return say("select notes to duplicate", true);
    double a = v.front().ms, b = a;
    for (const ENote &e : v) a = std::min(a, e.ms), b = std::max(b, e.ms);
    paste_clip(a + rhedit::dup_offset(a, b, S.beats.data(), (int)S.beats.size()), rhedit::clip_from(v), "duplicated");
}

// ctrl/cmd + V: paste mode (a ghost follows the mouse: a click places it); in paste mode, at the ghost.
void paste_key()
{
    if (S.clip.empty()) return say("nothing copied: select notes and ctrl+C first", true);
    if (S.paste_mode) return paste_clip(S.paste_at, S.clip, "pasted");
    S.paste_mode = true;
    char m[200];
    snprintf(m, sizeof m, "paste %d notes: click where the first goes (on the grid; alt: free), Enter or ctrl+V: at the ghost, Esc / right-click: cancel",
             (int)S.clip.size());
    say(m);
}

const char *const kGridNames[] = { "off", "1/1", "1/2", "1/3", "1/4", "1/6", "1/8" };
const int kGridDiv[] = { 0, 1, 2, 3, 4, 6, 8 };

void stick_feel()
{
    if (!ImGui::BeginPopup("Stick feel")) return;
    ImGui::TextUnformatted("How a stick motion becomes a hit (rhythm_take.h); the rhythm mode and recording both use it.");
    ImGui::TextDisabled("Distances in full stick throws (1 = centre to rim).");
    bool ch = false;
    ImGui::SetNextItemWidth(220);
    ch |= ImGui::SliderFloat("travel", &S.stick.travel, 0.15F, 1.5F, "%.2f");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("how far from where the motion started a hit needs");
    ImGui::SetNextItemWidth(220);
    ch |= ImGui::SliderFloat("neutral", &S.stick.neutral, 0.05F, 0.9F, "%.2f");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("the centre's circle: a hit ends outside it, so a return to the centre never hits");
    ImGui::SetNextItemWidth(220);
    ch |= ImGui::SliderFloat("rest ms", &S.stick.rest_ms, 10.0F, 200.0F, "%.0f");
    ImGui::SetNextItemWidth(220);
    ch |= ImGui::SliderFloat("rest radius", &S.stick.rest_radius, 0.01F, 0.4F, "%.3f");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("the stick rests while it moves less than this over rest ms: a slow drift never hits");
    ImGui::SetNextItemWidth(220);
    ch |= ImGui::SliderFloat("reverse", &S.stick.reverse, 0.05F, 1.0F, "%.2f");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("turning back this far from the farthest point starts a new motion (left-right-left: three hits)");
    ImGui::SetNextItemWidth(220);
    ch |= ImGui::SliderFloat("trigger", &S.stick.trigger, 10.0F, 250.0F, "%.0f");
    ImGui::SetNextItemWidth(220);
    ch |= ImGui::SliderFloat("d-pad padding ms", &S.stick.dpad_merge_ms, 0.0F, 120.0F, "%.0f");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("a new D-pad direction this soon after the last D-pad hit is that hit (a diagonal, a roll): in recording, the chart (closer D-pad "
                          "notes merge) and judging");
    ImGui::SeparatorText("stick holds");
    ImGui::SetNextItemWidth(220);
    ch |= ImGui::SliderFloat("hold angle", &S.stick.hold_angle, 5.0F, 60.0F, "%.0f deg");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("recording: a stick hit's hold lasts while the stick stays this close to the direction the flick settled at ...");
    ImGui::SetNextItemWidth(220);
    ch |= ImGui::SliderFloat("hold min", &S.stick.hold_min, 0.1F, 0.95F, "%.2f");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("... and at least this far out (full throws)");
    ImGui::SetNextItemWidth(220);
    ch |= ImGui::SliderFloat("play hold angle", &S.stick.play_hold_angle, 5.0F, 80.0F, "%.0f deg");
    ImGui::SetNextItemWidth(220);
    ch |= ImGui::SliderFloat("play hold min", &S.stick.play_hold_min, 0.1F, 0.95F, "%.2f");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("judging (the preview, the rhythm mode): the same, looser");
    ImGui::SetNextItemWidth(220);
    ch |= ImGui::SliderFloat("hold link ms", &S.stick.hold_link_ms, 0.0F, 250.0F, "%.0f");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("a stick hit this soon after the stick left its hold ends the hold at that hit: flick, hold, flick on is gapless");
    if (ch && !S.rec) det_reset();
    if (ImGui::Button("Defaults")) S.stick = rh_stick_default(), det_reset();
    ImGui::SameLine();
    if (ImGui::Button("Save")) {
        mkdir((S.user_dir + "/rhythm").c_str(), 0755);
        char *t = rh_stick_text(&S.stick);
        const std::string p = S.user_dir + "/rhythm/stick.toml";
        say(t && write_text(p, t) ? "saved " + p : "can't write " + p, !t);
        free(t);
    }
    ImGui::SameLine();
    ImGui::TextDisabled("hits seen: %d%s%s %s", S.pad_hits, S.last_hit_lane >= 0 ? "  last: " : "", S.last_hit_lane >= 0 ? rh_lane_name(S.last_hit_lane) : "",
                        S.last_hit_lane >= 0 ? S.last_hit_tag.c_str() : "");
    ImGui::EndPopup();
}

// The preview's fight option: a toggle, and its settings in a popup (the two fighters, the merge gap, the click).
void fight_popup()
{
    if (!ImGui::BeginPopup("##fightset")) return;
    fight_roster_load();
    {   // (the games the fight plays, each on its stage: P1's game is the fight's; rhythmfight_game.h)
        u32 ng = 0;
        const RfGameOps *const *gl = rf_game_list(&ng);
        std::string t = "THE FIGHT (P1's game:";
        for (u32 i = 0; i < ng; i++) t += std::string(i ? ", " : " ") + gl[i]->name + " on " + gl[i]->stage_label;
        ImGui::TextUnformatted((t + ")").c_str());
    }
    ImGui::TextDisabled("two CPU fighters land a contact (a hit, trade, clank, shield or dodge) on every note of the chart");
    for (int k = 0; k < 2; k++) {
        ImGui::PushID(k);
        ImGui::SetNextItemWidth(180);
        if (ImGui::BeginCombo(k ? "P2" : "P1", fight_label(S.fight_id[k]).c_str(), ImGuiComboFlags_HeightLarge)) {
            for (const auto &f : S.fight_roster)
                if (ImGui::Selectable(f.second.c_str(), f.first == S.fight_id[k])) S.fight_id[k] = f.first;
            ImGui::EndCombo();
        }
        ImGui::PopID();
        if (!k) ImGui::SameLine();
    }
    if (S.fight_roster.empty()) ImGui::TextColored(ImVec4(1.0F, 0.45F, 0.4F, 1.0F), "no fighters (no game the fight plays has its data open)");
    ImGui::SetNextItemWidth(220);
    ImGui::SliderInt("merge gap", &S.fight_gap, RF_MERGE_GAP_MIN, RF_MERGE_GAP_MAX, "%d ticks");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("notes closer than this to the note a contact is on are merged into that contact (a chord is always one).\n"
                          "%d ticks (%.0f ms) is the conductor's measured limit: the shortest spacing it holds on about 9 of 10 targets\n"
                          "(research/ui/rhythm_fight.md section 10); below it, about a third of the targets are missed.", RF_MERGE_GAP, RF_MERGE_GAP * 1000.0 / 60.0);
    ImGui::SameLine();
    if (ImGui::SmallButton("default")) S.fight_gap = RF_MERGE_GAP;
    ImGui::Checkbox("click on every target", &S.fight_click);
    ImGui::TextDisabled("(applies at the next Preview or Restart)");
    ImGui::EndPopup();
}

void fight_controls()
{
    ImGui::BeginDisabled(S.rec);
    ImGui::Checkbox("fight", &S.fight);
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("Preview with the fight: %s vs %s on their game's stage, a contact on every note (notes under %d ticks apart merged)",
                          fight_label(S.fight_id[0]).c_str(), fight_label(S.fight_id[1]).c_str(), S.fight_gap);
    ImGui::SameLine(0, 2);
    static bool dev_open = SDL_getenv("SM_RHS_FIGHT_SET") != nullptr;   // (dev: the settings open on the first frame, for a capture)
    if (ImGui::SmallButton("...##fight") || dev_open) ImGui::OpenPopup("##fightset"), dev_open = false;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("the fight's fighters, merge gap and click");
    fight_popup();
    // the hit sound's mode, the sound gate and the snap: their settings apply to the next sound that starts / exchange planned (the match is told
    // every frame: lv_frame)
    ImGui::SameLine();
    ImGui::SetNextItemWidth(80);
    if (ImGui::Combo("##fightmode", &S.fight_mode, kFightModes, RF_SND_COUNT)) S.gate = S.fight_mode == RF_SND_GATE, studio_cfg_save();
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("the fight's game sound around each note:\n"
                          "  blob: each contact's hit sound alone, cut to one short burst (%.0f ms, then a %.0f ms fall) whose attack is put on the note;\n"
                          "        voice lines, swings, steps and every other game sound muted (the default)\n"
                          "  gate: the sound gate below (sounds starting near a note at full level, the rest turned down)\n"
                          "  all: every game sound as the game plays it\n"
                          "  burst: a synthetic noise hit on each note instead of the game's (a comparison)\n"
                          "blob and burst plan each contact a frame before its note: a change between them and gate/all applies from the next preview",
                          (double)RF_BLOB_HOLD_MS, (double)RF_BLOB_DECAY_MS);
    ImGui::BeginDisabled(S.fight_mode == RF_SND_BLOB || S.fight_mode == RF_SND_BURST);
    ImGui::SameLine();
    S.gate = S.fight_mode == RF_SND_GATE;
    if (ImGui::Checkbox("sound gate", &S.gate)) S.fight_mode = S.gate ? RF_SND_GATE : RF_SND_ALL, studio_cfg_save();
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("the fight's game sounds at full level only when they start around a target (a chart note, merged as the fight merges them):\n"
                          "from %.0f ms ahead of it to %.0f ms past it. Any other sound (a move's wind-up, a landing, a step) plays at %s.\n"
                          "A sound keeps the level it started at for its whole length. The clicks are never gated.",
                          (double)S.gate_pre, (double)S.gate_post, S.gate_out <= RHS_GATE_MUTE_DB ? "no level (muted)" : (std::to_string((int)lroundf(S.gate_out)) + " dB").c_str());
    ImGui::SameLine(0, 2);
    if (ImGui::SmallButton("...##gate")) ImGui::OpenPopup("##gateset");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("the sound gate's window and the level outside it");
    if (ImGui::BeginPopup("##gateset")) {
        ImGui::TextUnformatted("THE SOUND GATE");
        ImGui::TextDisabled("a game sound plays at full level if it starts from 'before' ms ahead of a target to 'after' ms past it");
        ImGui::SetNextItemWidth(220);
        ImGui::DragFloat("before", &S.gate_pre, 1.0F, 0.0F, 1000.0F, "%.0f ms", ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::IsItemDeactivatedAfterEdit()) studio_cfg_save();
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("a sound starting this long before a target still plays at full level (default %.0f ms; drag, or double-click to type)", (double)RHS_GATE_PRE_MS);
        ImGui::SetNextItemWidth(220);
        ImGui::DragFloat("after", &S.gate_post, 1.0F, 0.0F, 2000.0F, "%.0f ms", ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::IsItemDeactivatedAfterEdit()) studio_cfg_save();
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("a sound starting this long after a target still plays at full level: the hit's own layers, the victim's cry\n"
                              "(default %.0f ms; drag, or double-click to type)", (double)RHS_GATE_POST_MS);
        ImGui::SetNextItemWidth(220);
        ImGui::SliderFloat("outside", &S.gate_out, RHS_GATE_MUTE_DB, 0.0F, S.gate_out <= RHS_GATE_MUTE_DB ? "mute" : "%.0f dB", ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::IsItemDeactivatedAfterEdit()) studio_cfg_save();
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("the level of the sounds that start away from every target (default %.0f dB; all the way left: muted)", (double)RHS_GATE_OUT_DB);
        if (ImGui::SmallButton("defaults")) S.gate_pre = RHS_GATE_PRE_MS, S.gate_post = RHS_GATE_POST_MS, S.gate_out = RHS_GATE_OUT_DB, studio_cfg_save();
        ImGui::EndPopup();
    }
    ImGui::EndDisabled();
    ImGui::BeginDisabled(S.fight_mode == RF_SND_BURST);
    ImGui::SameLine();
    if (ImGui::Checkbox("snap hits", &S.fight_snap)) studio_cfg_save();
    if (ImGui::IsItemHovered()) {
        if (S.fight_mode == RF_SND_BLOB)
            ImGui::SetTooltip("blob: a hit sound whose attack comes later than a frame after its contact (the heavy hits' slow rise) moves its contact\n"
                              "that many frames before the note, so the whole sound plays on it. Off: its start is trimmed instead (the attack still on\n"
                              "the note, within a few ms). Applies from the next exchange planned on. A dense chart can lose a few targets with it on.");
        else
            ImGui::SetTooltip("snap hits to notes: each contact is planned a few frames before its note by its hit sound's attack-to-peak time, and\n"
                              "the hit sound is held back by the rest of a frame (up to 16.7 ms after its contact), so its loudest moment lands on\n"
                              "the note. Applies from the next exchange planned on. A dense chart can lose a few more targets with it on.");
    }
    ImGui::EndDisabled();
}

void takes_controls()
{
    const bool rec = S.rec;
    if (rec) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.75F, 0.12F, 0.12F, 1.0F));
    if (ImGui::Button(rec ? "Stop recording" : "Record", ImVec2(120, 0))) {
        if (rec) pause_at(pos_now());
        else rec_start();
    }
    if (rec) ImGui::PopStyleColor();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("R, or Start on the pad: the song plays at the speed set; your pad's hits become a take");
    ImGui::SameLine();
    ImGui::BeginDisabled(rec || S.cn.empty());
    if (ImGui::Button("Preview")) lv_start(S.lv_from_playhead ? S.pause_ms : 0.0);
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("play the chart's notes as a rhythm level: the highway, every pad judged, a report when you pause or it ends");
    ImGui::SameLine();
    ImGui::Checkbox("from playhead", &S.lv_from_playhead);
    ImGui::SameLine();
    fight_controls();
    ImGui::SameLine();
    ImGui::SetNextItemWidth(120);
    ImGui::BeginDisabled(rec);
    ImGui::SliderFloat("##recspeed", &S.rec_speed, 0.5F, 1.0F, "speed %.2fx");
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button(S.playing && !rec ? "Pause" : "Play", ImVec2(60, 0))) {
        if (!rec) toggle_play();
    }
    ImGui::SameLine();
    if (ImGui::Button("|<")) seek(0.0), S.view0 = -(double)S.lead_ms - 200.0;
    ImGui::SameLine();
    if (ImGui::Checkbox("note clicks", &S.note_click)) {
        studio_cfg_save();
        if (click_on()) click_make();
        else if (S.env.audio) app_audio_rhythm_click(S.env.audio, nullptr, 0.0);
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("a tap sound on every chart note while the song plays (notes within 10 ms share one), to hear whether the notes sit "
                          "on the song, in the preview (and its fight) too; not while recording. Saved (rhythm/studio.toml)");
    ImGui::SameLine();
    ImGui::Text("%s / %d:%02d", fmt_ms(pos_now()).c_str(), (int)(S.song_ms / 60000.0), (int)fmod(S.song_ms / 1000.0, 60.0));
    ImGui::SameLine(0, 14);
    ImGui::SetNextItemWidth(105);
    ImGui::BeginDisabled(rec || S.lv_on);
    if (ImGui::DragFloat("##leadin", &S.lead_ms, 50.0F, 0.0F, (float)RH_LEAD_MAX_MS, "lead-in %.0f ms")) S.lead_ms = std::max(0.0F, std::min((float)RH_LEAD_MAX_MS, S.lead_ms));
    if (ImGui::IsItemDeactivatedAfterEdit()) studio_cfg_save(), S.pause_ms = std::max(S.pause_ms, t_min());
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("the lead-in: Play, Record and Preview from the song's start (0:00) begin this long before it, the song starting at 0:00; "
                          "the playhead goes back into it too (the timeline left of 0). The rhythm mode uses it too. Saved (rhythm/studio.toml)");
    ImGui::SameLine(0, 14);
    latency_field("the output's latency (--audio-offset-ms; measure it with Calibrate...): taken off every hit, scaled by the speed");
    ImGui::SameLine();
    ImGui::BeginDisabled(rec || S.lv_on || S.takes.empty());
    if (ImGui::Button("Shift takes...")) shift_open();
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("move the selected take (a note of it selected, or its label clicked), or every take, to the latency field's value (or by N ms): "
                          "for takes recorded before the latency was calibrated");
    shift_dialog();
    ImGui::SameLine(0, 14);
    const bool flash = S.last_hit_lane >= 0 && SDL_GetTicksNS() - S.last_hit_ns < 250000000ull;
    if (!S.npads) ImGui::TextColored(ImVec4(1.0F, 0.45F, 0.4F, 1.0F), "no pad");
    else {   // every connected pad (its tag: "port 2"), the one that hit last lit; how their hits are timed (input.h "Time-stamped samples")
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(ImVec4(0.5F, 0.9F, 0.6F, 1.0F), "pads:");
        std::string tip;
        const RecPad *any = nullptr;
        for (const RecPad &rp : S.pads) {
            if (!rp.on) continue;
            any = any ? any : &rp;
            ImGui::SameLine(0, 5);
            const bool lit = flash && rp.tag == S.last_hit_tag;
            if (lit) ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kLaneCol[S.last_hit_lane]), "%s", rp.tag.c_str());
            else ImGui::TextColored(ImVec4(0.5F, 0.9F, 0.6F, 1.0F), "%s", rp.tag.c_str());
            tip += rp.tag + ": " + rp.name + " (" + rp.label + ")\n";
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", (tip + "every connected pad is recorded, each with its own hit detector, into one take").c_str());
        ImGui::SameLine(0, 10);
        const char *tm = pads_timing();
        const bool frame = !strcmp(tm, "frame"), router = !strcmp(tm, "router"), mixed = !strcmp(tm, "mixed");
        const double per = input_stamp_period_ms();
        const char *label = any ? any->label : "frame poll";
        if (mixed) ImGui::TextColored(ImVec4(1.0F, 0.75F, 0.35F, 1.0F), "timing: mixed (see the pads)");
        else if (frame) ImGui::TextColored(ImVec4(1.0F, 0.75F, 0.35F, 1.0F), "timing: %s (~%.0f ms)", label, S.frame_ms);
        else if (router) ImGui::TextColored(ImVec4(0.5F, 0.9F, 0.6F, 1.0F), "timing: %s (kernel stamps)", label);
        else ImGui::TextColored(ImVec4(0.5F, 0.9F, 0.6F, 1.0F), "timing: %s (~%.1f ms)", label, per > 0.0 ? per : 1.0);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip(frame ? "the pads are read once a frame: a hit is timed to the frame that saw it (up to a frame late)"
                                    : "each hit is timed by its input event's own time and placed at the song's position at that instant");
    }
    ImGui::SameLine();
    if (flash) ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kLaneCol[S.last_hit_lane]), "%s %s", rh_lane_name(S.last_hit_lane), S.last_hit_tag.c_str());
    else ImGui::TextDisabled("    ");
    ImGui::SameLine(0, 14);
    if (ImGui::Button("Stick feel")) ImGui::OpenPopup("Stick feel");
    stick_feel();
    // combine and the selection
    int nuse = 0;
    for (const TakeRow &r : S.takes) nuse += r.use;
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Combine:");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(90);
    ImGui::InputInt("of the ticked takes", &S.comb_n);
    S.comb_n = std::max(1, S.comb_n);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(80);
    ImGui::DragFloat("##win", &S.comb_w, 0.5F, 5.0F, 200.0F, "+-%.0f ms");
    ImGui::SameLine();
    int gi = 0;
    for (int i = 0; i < 7; i++)
        if (kGridDiv[i] == S.comb_div) gi = i;
    ImGui::SetNextItemWidth(70);
    if (ImGui::Combo("grid", &gi, kGridNames, 7)) S.comb_div = kGridDiv[gi];
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("the beat map's grid (beats from the Beats screen): Combine snaps to it, G snaps the selection");
    ImGui::SameLine();
    ImGui::BeginDisabled(nuse == 0);
    if (ImGui::Button("Propose")) propose();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(S.pn.empty());
    int psel = 0;
    for (const ENote &e : S.pn) psel += e.sel;
    char ab[48];
    snprintf(ab, sizeof ab, psel ? "Accept %d selected" : "Accept all %d", psel ? psel : (int)S.pn.size());
    if (ImGui::Button(ab)) accept_proposal();
    ImGui::SameLine();
    if (ImGui::Button("Discard")) S.pn.clear(), say("proposal discarded");
    ImGui::EndDisabled();
    ImGui::SameLine(0, 18);
    const int nsel = count_sel();
    ImGui::BeginDisabled(nsel == 0);
    if (ImGui::Button("Add to chart")) add_selected();
    ImGui::SameLine();
    if (ImGui::Button("Delete")) delete_selected();
    ImGui::SameLine();
    if (ImGui::Button("Snap")) snap_selected();
    ImGui::SameLine();
    if (ImGui::Button("Hold/Tap")) toggle_hold_selected();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("H: the selected chart notes, taps to holds and holds to taps (drag a hold's end in the chart row to size it)");
    ImGui::EndDisabled();
    ImGui::SameLine(0, 14);
    ImGui::SetNextItemWidth(90);
    if (ImGui::DragFloat("##holdmin", &S.hold_min, 5.0F, 50.0F, 2000.0F, "hold >= %.0f ms")) {
        S.hold_min = std::max(50.0F, std::min(2000.0F, S.hold_min));
        proposal_holds();
    }
    if (ImGui::IsItemDeactivatedAfterEdit()) studio_cfg_save();
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("the hold threshold: a take hit held at least this long becomes a hold note when it goes into the chart (and in Combine's proposal, "
                          "when most of the agreeing takes held it that long); shorter, a tap. Saved for the studio (rhythm/studio.toml)");
    ImGui::SameLine();
    ImGui::BeginDisabled(S.nundo.empty());
    if (ImGui::Button("Undo")) notes_undo(true);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(S.nredo.empty());
    if (ImGui::Button("Redo")) notes_undo(false);
    ImGui::EndDisabled();
    ImGui::SameLine(0, 14);
    ImGui::TextDisabled("%d selected", nsel);
    ImGui::SameLine(0, 18);
    if (ImGui::Button("Section note")) sec_new();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("N: a text note on a span of the song (the selected notes' span, else the playhead), on the NOTES row; or drag on that row");
    ImGui::SameLine(0, 18);
    ImGui::BeginDisabled(S.clip.empty());
    if (ImGui::Button("Paste at...")) ImGui::OpenPopup("##pasteoff");
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("the copied notes pasted an exact offset from where they were copied (ctrl+C copies the selection, ctrl+V pastes where you click)");
    if (ImGui::BeginPopup("##pasteoff")) {
        ImGui::Text("%d copied notes, from %s", (int)S.clip.size(), fmt_ms(S.clip_ms0).c_str());
        ImGui::SetNextItemWidth(110);
        const bool enter = ImGui::InputFloat("##off", &S.paste_off, S.paste_unit ? 10.0F : 1.0F, S.paste_unit ? 100.0F : 4.0F, S.paste_unit ? "%.1f" : "%.3f", ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        ImGui::RadioButton("beats", &S.paste_unit, 0);
        ImGui::SameLine();
        ImGui::RadioButton("ms", &S.paste_unit, 1);
        if (S.paste_unit == 0 && S.beats.size() < 2) ImGui::TextDisabled("(no beat map: a beat is 500 ms)");
        if (ImGui::Button("Paste") || enter) paste_offset((double)S.paste_off, S.paste_unit == 0), ImGui::CloseCurrentPopup();
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

// One row's drawing and hit testing: its notes (song ms, lane), their selection flags.
constexpr float kTakesSbW = 12.0F;    // the takes' scrollbar, right of the timeline
constexpr float kCollHeadH = 22.0F;   // the "Collapsed" group's header row
struct RowView {
    int kind;          // 0 the chart, 1 the proposal, 2 the take being recorded, 3 a take, 4 the "Collapsed" group's header
    int take;
    float y, lane_h;
};

void takes_view(ImVec2 p0, ImVec2 sz)
{
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImGuiIO &io = ImGui::GetIO();
    const float label_w = 190.0F, ruler_h = 20.0F, wave_h = S.wave_view ? 108.0F : 64.0F;   // (bands' three lanes and the spectrogram want the height)
    const float x0 = p0.x + label_w, W = std::max(50.0F, sz.x - label_w - kTakesSbW), top = p0.y, bot = p0.y + sz.y;
    auto X = [&](double ms) { return x0 + (float)((ms - S.view0) / S.span * W); };
    auto MS = [&](float x) { return S.view0 + (double)(x - x0) / W * S.span; };
    // the section notes' row, under the waveform: a band a note (a point: a flag), stacked in up to three sub-rows where they overlap
    const float secs_top = top + ruler_h + wave_h + 4.0F, sub_h = 18.0F;
    struct SecLay { double a, b; float x0, x1, end; int sub; };
    std::vector<SecLay> sl(S.secs.size());
    int nsub = 1;
    {
        std::vector<float> sub_end;
        for (size_t i = 0; i < S.secs.size(); i++) {
            SecLay &L = sl[i];
            L.a = S.secs[i].a, L.b = S.secs[i].b;
            if ((int)i == S.sec_drag && S.sec_mode >= 0 && S.sec_mode < 3 && S.sec_moved) L.a = S.sec_a, L.b = S.sec_b;   // (as dragged so far)
            L.x0 = X(L.a), L.x1 = L.b > L.a ? std::max(X(L.b), L.x0 + 4.0F) : L.x0;
            const std::string &t = S.secs[i].text;
            const size_t nl = t.find('\n');
            const float tw = ImGui::CalcTextSize(t.c_str(), nl == std::string::npos ? nullptr : t.c_str() + nl).x;
            L.end = L.b > L.a ? L.x1 + 2.0F : L.x0 + std::min(160.0F, tw + 14.0F);   // (a point's label: to its right, 160 px at most)
            int k = 0;
            while (k < (int)sub_end.size() && sub_end[k] > L.x0) k++;
            if (k == (int)sub_end.size()) {
                if (k < 3) sub_end.push_back(L.end);
                else k = 2;   // (a fourth overlap: drawn over the third)
            }
            sub_end[k] = std::max(sub_end[k], L.end), L.sub = k;
        }
        nsub = std::max(1, (int)sub_end.size());
    }
    const float secs_h = nsub * sub_h + 4.0F;
    const float areas_top = secs_top + secs_h + 2.0F, areas_h = 22.0F;   // (the contest areas' row)
    const float rows_top = areas_top + areas_h + 6.0F;
    auto sec_rect = [&](int i, float *y0, float *y1) { *y0 = secs_top + 2.0F + sl[i].sub * sub_h, *y1 = *y0 + sub_h - 2.0F; };
    // the note under a point and what a drag there does (0 move, 1 its start, 2 its end); -1 none
    auto sec_hit = [&](ImVec2 m, int *mode) -> int {
        for (int i = (int)sl.size() - 1; i >= 0; i--) {
            float y0, y1;
            sec_rect(i, &y0, &y1);
            const SecLay &L = sl[i];
            if (m.y < y0 || m.y >= y1 || m.x < L.x0 - 5.0F || m.x > std::max(L.x1, L.end) + 3.0F) continue;
            *mode = 0;
            if (L.b > L.a) {
                const float d0 = fabsf(m.x - L.x0), d1 = fabsf(m.x - L.x1);
                if (d0 <= 5.0F && d0 <= d1) *mode = 1;
                else if (d1 <= 5.0F) *mode = 2;
            } else if (m.x > L.x0 + 2.0F && m.x <= L.x0 + 7.0F)
                *mode = 2;   // (a point's right side: drag it out into a span)
            return i;
        }
        return -1;
    };
    // a drag's time on the beat grid when one is set (alt: free)
    auto sec_snap = [&](double ms) {
        ms = std::max(0.0, ms);
        if (S.comb_div > 0 && S.beats.size() >= 2 && !io.KeyAlt) ms = rh_grid_snap(S.beats.data(), (s32)S.beats.size(), S.comb_div, ms);
        return ms;
    };
    // the rows
    std::vector<RowView> rows;
    float y = rows_top;
    rows.push_back(RowView{ 0, -1, y, 13.0F }), y += 130.0F + 10.0F;
    if (!S.pn.empty()) rows.push_back(RowView{ 1, -1, y, 9.0F }), y += 90.0F + 10.0F;
    if (S.rec) rows.push_back(RowView{ 2, -1, y, kTakeLaneH }), y += kTakeLaneH * RH_LANES + 8.0F;
    // the takes' area under those (pinned): it scrolls (shift + wheel, the wheel over the labels, its scrollbar); the takes, then the
    // "Collapsed" group's header (kind 4) and, expanded, its takes
    const float takes_top = std::min(y, bot), area_h = std::max(0.0F, bot - takes_top);
    y = takes_top - S.rows_scroll;
    int ncoll = 0, ncoll_use = 0;
    for (int k = 0; k < (int)S.takes.size(); k++) {
        if (S.takes[k].collapsed) ncoll++, ncoll_use += S.takes[k].use;
        else rows.push_back(RowView{ 3, k, y, kTakeLaneH }), y += kTakeLaneH * RH_LANES + 8.0F;
    }
    if (ncoll) {
        rows.push_back(RowView{ 4, -1, y, kCollHeadH / RH_LANES }), y += kCollHeadH + 8.0F;
        if (S.coll_open)
            for (int k = 0; k < (int)S.takes.size(); k++)
                if (S.takes[k].collapsed) rows.push_back(RowView{ 3, k, y, kTakeLaneH }), y += kTakeLaneH * RH_LANES + 8.0F;
    }
    const float content_h = y + S.rows_scroll - takes_top;
    auto in_view = [&](const RowView &r, float yy) { return r.kind < 3 || (yy >= takes_top && yy < bot); };   // (a take row: in the takes' area)
    // the notes of a row: (ms, lane, selected)
    auto row_n = [&](const RowView &r) -> int {
        return r.kind == 0 ? (int)S.cn.size() : r.kind == 1 ? (int)S.pn.size() : r.kind == 2 ? (int)S.rec_take.n : r.kind == 3 ? (int)S.takes[r.take].t.n : 0;
    };
    auto row_note = [&](const RowView &r, int i, double *ms, int *lane, bool *sel) {
        if (r.kind == 0) *ms = S.cn[i].ms, *lane = S.cn[i].lane, *sel = S.cn[i].sel;
        else if (r.kind == 1) *ms = S.pn[i].ms, *lane = S.pn[i].lane, *sel = S.pn[i].sel;
        else if (r.kind == 2) *ms = S.rec_take.note[i].ms, *lane = S.rec_take.note[i].lane, *sel = false;
        else *ms = S.takes[r.take].t.note[i].ms, *lane = S.takes[r.take].t.note[i].lane, *sel = S.takes[r.take].sel[(size_t)i] != 0;
    };
    auto set_sel = [&](const RowView &r, int i, bool v) {
        if (r.kind == 0) S.cn[i].sel = v;
        else if (r.kind == 1) S.pn[i].sel = v;
        else if (r.kind == 3) S.takes[r.take].sel[(size_t)i] = v;
    };
    // a chart hold's end under a point (its note; -1 none): the end's handle, a few pixels either side
    auto hold_end_hit = [&](ImVec2 m) {
        const RowView &r = rows[0];
        if (m.y < r.y || m.y >= r.y + r.lane_h * RH_LANES) return -1;
        const int lane = (int)((m.y - r.y) / r.lane_h);
        int best = -1;
        float bd = 5.0F;
        for (int i = 0; i < (int)S.cn.size(); i++) {
            if (S.cn[i].lane != lane || S.cn[i].hold <= 0.0) continue;
            const float dx = fabsf(X(S.cn[i].ms + S.cn[i].hold) - m.x);
            if (dx < bd) bd = dx, best = i;
        }
        return best;
    };
    // the note under a point: (row, index), -1 none
    auto hit = [&](ImVec2 m, int *ri, int *ni) {
        *ri = *ni = -1;
        float best = 6.0F;
        for (int k = 0; k < (int)rows.size(); k++) {
            const RowView &r = rows[k];
            if (m.y < r.y || m.y >= r.y + r.lane_h * RH_LANES || !in_view(r, m.y)) continue;
            const int lane = (int)((m.y - r.y) / r.lane_h);
            for (int i = 0, n = row_n(r); i < n; i++) {
                double ms;
                int l;
                bool s;
                row_note(r, i, &ms, &l, &s);
                if (l != lane) continue;
                const float d = fabsf(X(ms) - m.x);
                if (d < best) best = d, *ri = k, *ni = i;
            }
        }
    };
    // the ruler and the waveform: a click seeks; paused, a drag scrubs (snapped, a grain at each step)
    ImGui::SetCursorScreenPos(ImVec2(x0, top));
    ImGui::InvisibleButton("##tk_ruler", ImVec2(W, ruler_h + wave_h));
    if (ImGui::IsItemActivated()) S.scrub_last = NAN;
    if (ImGui::IsItemActive() && !S.rec) {
        if (!S.playing) scrub_to(MS(io.MousePos.x), scrub_step());
        else if (ImGui::IsItemActivated()) seek(MS(io.MousePos.x));
    }
    const bool top_act = ImGui::IsItemActive() && !S.playing && !S.rec;
    const bool top_hov = ImGui::IsItemHovered();
    // the section notes' row: drag on it to add a note, drag a band to move it (its edges: resize), click seeks to it, double-click edits
    // (on the empty row: a point note there), right-click: the menu
    ImGui::SetCursorScreenPos(ImVec2(x0, secs_top));
    ImGui::InvisibleButton("##tk_secs", ImVec2(W, secs_h), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    const bool secs_hov = ImGui::IsItemHovered();
    if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        int mode = 0;
        const int i = sec_hit(io.MousePos, &mode);
        S.sec_ms0 = MS(io.MousePos.x), S.sec_x0 = io.MousePos.x, S.sec_moved = false;
        if (i >= 0) S.sec_drag = i, S.sec_mode = mode, S.sec_a = S.secs[i].a, S.sec_b = S.secs[i].b, S.sec_sel = i, clear_sel();
        else S.sec_drag = -1, S.sec_mode = 3, S.sec_a = S.sec_b = sec_snap(S.sec_ms0);
    }
    if (ImGui::IsItemActive() && S.sec_mode >= 0 && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        if (fabsf(io.MousePos.x - S.sec_x0) >= 4.0F) S.sec_moved = true;
        if (S.sec_moved) {
            const double m = MS(io.MousePos.x);
            if (S.sec_mode == 3) {
                const double p = sec_snap(S.sec_ms0), q = sec_snap(m);
                S.sec_a = std::min(p, q), S.sec_b = std::max(p, q);
            } else if (S.sec_drag >= 0 && S.sec_drag < (int)S.secs.size()) {
                const Sect &o = S.secs[S.sec_drag];
                if (S.sec_mode == 0) S.sec_a = sec_snap(o.a + (m - S.sec_ms0)), S.sec_b = S.sec_a + (o.b - o.a);
                else if (S.sec_mode == 1) S.sec_a = std::min(sec_snap(m), o.b), S.sec_b = o.b;
                else S.sec_a = o.a, S.sec_b = std::max(sec_snap(m), o.a);
            }
        }
    }
    if (ImGui::IsItemDeactivated() && S.sec_mode >= 0) {
        if (S.sec_mode == 3) {
            if (S.sec_moved && S.sec_b > S.sec_a) sec_edit_begin(-2, S.sec_a, S.sec_b, "");   // (a span drawn: its text next)
            else {
                S.sec_sel = -1;
                if (!S.rec) seek(MS(io.MousePos.x));
            }
        } else if (S.sec_drag >= 0 && S.sec_drag < (int)S.secs.size()) {
            const Sect &o = S.secs[S.sec_drag];
            if (S.sec_moved && (S.sec_a != o.a || S.sec_b != o.b)) {
                std::vector<Sect> nv = S.secs;
                nv[S.sec_drag].a = S.sec_a, nv[S.sec_drag].b = S.sec_b;
                secs_set(nv, S.sec_mode == 0 ? "section note moved" : "section note resized", S.sec_drag);
            } else if (!S.sec_moved && !S.rec)
                seek(o.a);   // (a click: the playhead to its start; P plays its span)
        }
        S.sec_drag = S.sec_mode = -1, S.sec_moved = false;
    }
    if (secs_hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        int mode = 0;
        const int i = sec_hit(io.MousePos, &mode);
        if (i >= 0) sec_edit_begin(i, S.secs[i].a, S.secs[i].b, S.secs[i].text);
        else {
            const double ms = sec_snap(MS(io.MousePos.x));
            sec_edit_begin(-2, ms, ms, "");
        }
        S.sec_drag = S.sec_mode = -1, S.sec_moved = false;
    }
    if (secs_hov && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        int mode = 0;
        const int i = sec_hit(io.MousePos, &mode);
        if (i >= 0) S.sec_menu = S.sec_sel = i, clear_sel(), ImGui::OpenPopup("##secmenu");
    }
    if (ImGui::BeginPopup("##secmenu")) {
        const int i = S.sec_menu;
        if (i >= 0 && i < (int)S.secs.size()) {
            ImGui::TextDisabled("%s - %s", fmt_ms(S.secs[i].a).c_str(), fmt_ms(S.secs[i].b).c_str());
            if (ImGui::MenuItem("Edit the text", "E")) sec_edit_begin(i, S.secs[i].a, S.secs[i].b, S.secs[i].text);
            if (ImGui::MenuItem("Play its span", "P", false, !S.rec)) sec_play(i);
            if (ImGui::MenuItem("Delete", "Del")) sec_delete(i), S.sec_sel = -1;
        }
        ImGui::EndPopup();
    }
    if (secs_hov && S.sec_mode < 0) {
        int mode = 0;
        if (sec_hit(io.MousePos, &mode) >= 0 && mode) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    }
    if (S.sec_mode == 1 || S.sec_mode == 2) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    // the contest areas' row (research/ui/rhythm_fight.md §15): drag on the empty row to add an area (its span, finalized at its end, its blow
    // RH_CONTEST_GAP_MS later); drag an area to move it, its edges to resize it, its F and B markers to move its finalize point and its blow;
    // click: the playhead to its start; right-click: KO on or off, the blow at the minimum gap, delete
    auto ar_hit = [&](ImVec2 m, int *mode) -> int {
        if (m.y < areas_top || m.y >= areas_top + areas_h) return -1;
        for (int i = (int)S.areas.size() - 1; i >= 0; i--) {
            const RhContest &a = (i == S.ar_drag && S.ar_moved) ? S.ar_cur : S.areas[i];
            const float xs = X(a.start_ms), xe = X(a.end_ms), xf = X(a.finalize_ms), xb = X(a.blow_ms);
            if (fabsf(m.x - xb) <= 6.0F) return *mode = 4, i;
            if (fabsf(m.x - xf) <= 6.0F) return *mode = 3, i;
            if (m.x < xs - 4.0F || m.x > xe + 4.0F) continue;
            *mode = fabsf(m.x - xs) <= 4.0F ? 1 : fabsf(m.x - xe) <= 4.0F ? 2 : 0;
            return i;
        }
        return -1;
    };
    ImGui::SetCursorScreenPos(ImVec2(x0, areas_top));
    ImGui::InvisibleButton("##tk_areas", ImVec2(W, areas_h), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    const bool areas_hov = ImGui::IsItemHovered();
    if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        int mode = 0;
        const int i = ar_hit(io.MousePos, &mode);
        S.ar_ms0 = MS(io.MousePos.x), S.ar_x0 = io.MousePos.x, S.ar_moved = false;
        if (i >= 0) S.ar_drag = i, S.ar_mode = mode, S.ar_cur = S.areas[i], S.ar_sel = i, S.sec_sel = -1;
        else S.ar_drag = -1, S.ar_mode = 5, S.ar_cur = RhContest{}, S.ar_cur.start_ms = S.ar_cur.end_ms = sec_snap(S.ar_ms0);
    }
    if (ImGui::IsItemActive() && S.ar_mode >= 0 && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        if (fabsf(io.MousePos.x - S.ar_x0) >= 4.0F) S.ar_moved = true;
        if (S.ar_moved) {
            const double m = sec_snap(MS(io.MousePos.x)), tick = 1000.0 / 60.0;
            RhContest &c = S.ar_cur;
            if (S.ar_mode == 5) {
                const double p = sec_snap(S.ar_ms0);
                c.start_ms = std::min(p, m), c.end_ms = c.finalize_ms = std::max(p, m);
                c.blow_ms = c.finalize_ms + ceil(RH_CONTEST_GAP_MS / tick) * tick;
            } else if (S.ar_drag >= 0 && S.ar_drag < (int)S.areas.size()) {
                const RhContest &o = S.areas[S.ar_drag];
                c = o;
                if (S.ar_mode == 0) {
                    const double d = sec_snap(o.start_ms + (MS(io.MousePos.x) - S.ar_ms0)) - o.start_ms;
                    c.start_ms += d, c.end_ms += d, c.finalize_ms += d, c.blow_ms += d;
                } else if (S.ar_mode == 1) c.start_ms = std::min(m, o.finalize_ms - tick);
                else if (S.ar_mode == 2) c.end_ms = std::max(m, o.finalize_ms);
                else if (S.ar_mode == 3) {   // (past the span's end: the end goes with it; never onto or past the blow)
                    c.finalize_ms = std::min(std::max(m, o.start_ms + tick), o.blow_ms - tick);
                    if (c.finalize_ms > c.end_ms) c.end_ms = c.finalize_ms;
                    if (o.end_ms == o.finalize_ms) c.end_ms = c.finalize_ms;   // (an area finalized at its end stays so)
                } else c.blow_ms = std::max(m, o.finalize_ms + tick);
            }
            c.start = (s32)lround(c.start_ms * 0.06), c.end = (s32)lround(c.end_ms * 0.06), c.finalize = (s32)lround(c.finalize_ms * 0.06), c.blow = (s32)lround(c.blow_ms * 0.06);
        }
    }
    if (ImGui::IsItemDeactivated() && S.ar_mode >= 0) {
        if (S.ar_mode == 5) {
            if (S.ar_moved && S.ar_cur.end_ms - S.ar_cur.start_ms >= 100.0) {
                std::vector<RhContest> nv = S.areas;
                nv.push_back(S.ar_cur);
                areas_set(nv, "contest area added", (int)nv.size() - 1);
            } else if (!S.ar_moved && !S.rec) {
                S.ar_sel = -1;
                seek(MS(io.MousePos.x));
            }
        } else if (S.ar_drag >= 0 && S.ar_drag < (int)S.areas.size()) {
            if (S.ar_moved && !same_areas(std::vector<RhContest>{ S.ar_cur }, std::vector<RhContest>{ S.areas[S.ar_drag] })) {
                std::vector<RhContest> nv = S.areas;
                nv[S.ar_drag] = S.ar_cur;
                static const char *const kWhat[5] = { "contest area moved", "contest area's start moved", "contest area's end moved", "contest area's finalize point moved", "contest area's blow moved" };
                areas_set(nv, kWhat[S.ar_mode], S.ar_drag);
            } else if (!S.ar_moved && !S.rec)
                seek(S.areas[S.ar_drag].start_ms);
        }
        S.ar_drag = S.ar_mode = -1, S.ar_moved = false;
    }
    if (areas_hov && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        int mode = 0;
        const int i = ar_hit(io.MousePos, &mode);
        if (i >= 0) S.ar_menu = S.ar_sel = i, ImGui::OpenPopup("##armenu");
    }
    if (ImGui::BeginPopup("##armenu")) {
        const int i = S.ar_menu;
        if (i >= 0 && i < (int)S.areas.size()) {
            const RhContest &a = S.areas[i];
            ImGui::TextDisabled("contest %d: %s - %s, finalized %s, blow %s", i + 1, fmt_ms(a.start_ms).c_str(), fmt_ms(a.end_ms).c_str(), fmt_ms(a.finalize_ms).c_str(), fmt_ms(a.blow_ms).c_str());
            if (ImGui::MenuItem("KO blow (the loser off the stage)", nullptr, a.ko)) {
                std::vector<RhContest> nv = S.areas;
                nv[i].ko = !nv[i].ko;
                areas_set(nv, nv[i].ko ? "contest area's blow: a KO" : "contest area's blow: on the stage", i);
            }
            if (ImGui::MenuItem("Blow at the minimum gap")) {
                std::vector<RhContest> nv = S.areas;
                const double tick = 1000.0 / 60.0;
                nv[i].blow_ms = nv[i].finalize_ms + ceil(RH_CONTEST_GAP_MS / tick) * tick;
                areas_set(nv, "contest area's blow at the minimum gap", i);
            }
            if (ImGui::MenuItem("Finalize at its end")) {
                std::vector<RhContest> nv = S.areas;
                nv[i].finalize_ms = nv[i].end_ms;
                if (nv[i].blow_ms <= nv[i].finalize_ms) nv[i].blow_ms = nv[i].finalize_ms + RH_CONTEST_GAP_MS;
                areas_set(nv, "contest area finalized at its end", i);
            }
            if (ImGui::MenuItem("Delete")) {
                std::vector<RhContest> nv = S.areas;
                nv.erase(nv.begin() + i);
                areas_set(nv, "contest area deleted");
            }
        }
        ImGui::EndPopup();
    }
    if (areas_hov && S.ar_mode < 0) {
        int mode = 0;
        const int i = ar_hit(io.MousePos, &mode);
        if (i >= 0 && mode) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        if (i >= 0) {
            bool warn;
            const char *e = area_problem(i, &warn);
            const RhContest &a = S.areas[i];
            ImGui::SetTooltip("contest %d: %s - %s\nF: the score is finalized at %s (the notes from the start to here count)\nB: the winner's critical blow at %s (%.2f s later%s)%s%s%s",
                              i + 1, fmt_ms(a.start_ms).c_str(), fmt_ms(a.end_ms).c_str(), fmt_ms(a.finalize_ms).c_str(), fmt_ms(a.blow_ms).c_str(),
                              (a.blow_ms - a.finalize_ms) / 1000.0, a.ko ? ", a KO" : "", e ? "\nERROR: " : warn ? "\nWARNING: " : "", e ? e : "",
                              !e && warn ? (a.blow_ms - a.finalize_ms < RH_CONTEST_GAP_MS ? "the blow comes sooner than the conductor can plan it for sure (it may be missed)" : "a very short area") : "");
        } else if (S.areas.empty())
            ImGui::SetTooltip("drag here to add a contest area: who scores best in it lands a critical blow after it");
    }
    if (S.ar_mode >= 1 && S.ar_mode <= 4) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    // the "Collapsed" group's header: a click shows or hides its takes (before the rows' button: it wins the mouse over its strip)
    for (const RowView &r : rows)
        if (r.kind == 4 && area_h > 0.0F) {
            ImGui::PushClipRect(ImVec2(p0.x, takes_top), ImVec2(x0 + W, bot), true);
            ImGui::SetCursorScreenPos(ImVec2(p0.x, r.y));
            if (ImGui::InvisibleButton("##tk_coll", ImVec2(x0 + W - p0.x, kCollHeadH))) S.coll_open = !S.coll_open, takes_state_save();
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s the collapsed takes (their arrow button puts one back with the takes)%s", S.coll_open ? "hide" : "show",
                                  ncoll_use ? "\nCombine still reads the ticked ones" : "");
            ImGui::PopClipRect();
        }
    // the takes' scrollbar (right of the timeline): drag (or click) to scroll
    const float sb_x = x0 + W, max_scroll = std::max(0.0F, content_h - area_h);
    const float thumb_h = content_h > 0.0F ? std::max(24.0F, area_h * std::min(1.0F, area_h / content_h)) : area_h;
    bool sb_act = false;
    if (max_scroll > 0.0F && area_h > 30.0F) {
        ImGui::SetCursorScreenPos(ImVec2(sb_x, takes_top));
        ImGui::InvisibleButton("##tk_sb", ImVec2(kTakesSbW, area_h));
        if ((sb_act = ImGui::IsItemActive())) S.rows_scroll = (io.MousePos.y - takes_top - thumb_h * 0.5F) / std::max(1.0F, area_h - thumb_h) * max_scroll;
    }
    // the rows' area
    const float rows_area_h = std::max(10.0F, bot - rows_top);
    ImGui::SetCursorScreenPos(ImVec2(x0, rows_top));
    ImGui::InvisibleButton("##tk_rows", ImVec2(W, rows_area_h), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    const bool rows_hov = ImGui::IsItemHovered();
    const bool shift = io.KeyShift, cmd = io.KeyCtrl || io.KeySuper;
    // paste mode: the clipboard's first note at the mouse over the timeline, else at the playhead; on the grid when one is set (alt: free)
    if (S.paste_mode) {
        const bool over = io.MousePos.x >= x0 && io.MousePos.x <= x0 + W && io.MousePos.y >= top && io.MousePos.y < bot && ImGui::IsWindowHovered();
        const double at = S.dev_paste_at >= 0.0 ? S.dev_paste_at : over ? MS(io.MousePos.x) : pos_now();
        S.paste_at = std::max(0.0, rhedit::snap(at, S.beats.data(), (int)S.beats.size(), S.comb_div, !io.KeyAlt));
    }
    const int hold_hov = rows_hov && S.hdrag < 0 && !S.ndrag && !S.box ? hold_end_hit(io.MousePos) : -1;
    if (hold_hov >= 0 || S.hdrag >= 0) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    if (S.paste_mode && ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {   // paste mode: a click places the ghost
        paste_clip(S.paste_at, S.clip, "pasted");
    } else if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && hold_hov >= 0) {   // a hold's end: drag it to size the hold
        S.sec_sel = -1;
        S.hdrag = hold_hov, S.hdrag_len = S.cn[hold_hov].hold;
    } else if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        int ri, ni;
        S.sec_sel = -1;   // (the notes' selection and a section note's are one or the other)
        hit(io.MousePos, &ri, &ni);
        if (ri >= 0) {
            double ms;
            int l;
            bool s;
            row_note(rows[ri], ni, &ms, &l, &s);
            if (!shift && !cmd && !s) clear_sel();
            set_sel(rows[ri], ni, cmd ? !s : true);
            if ((rows[ri].kind == 0 || rows[ri].kind == 1) && !cmd) S.ndrag = true, S.ndrag_ms0 = MS(io.MousePos.x), S.ndrag_d = 0.0;
        } else {
            if (!shift && !cmd) clear_sel();
            S.box = true, S.box0 = io.MousePos;
        }
    }
    if (ImGui::IsItemActive() && S.ndrag) S.ndrag_d = MS(io.MousePos.x) - S.ndrag_ms0;
    if (ImGui::IsItemActive() && S.hdrag >= 0 && S.hdrag < (int)S.cn.size()) {   // (the end on the grid when one is set; alt: free)
        double end = MS(io.MousePos.x);
        if (S.comb_div > 0 && S.beats.size() >= 2 && !io.KeyAlt) end = rh_grid_snap(S.beats.data(), (s32)S.beats.size(), S.comb_div, end);
        S.hdrag_len = std::max(0.0, end - S.cn[S.hdrag].ms);
    }
    if (ImGui::IsItemDeactivated() && S.hdrag >= 0) {
        if (S.hdrag < (int)S.cn.size() && S.hdrag_len != S.cn[S.hdrag].hold) {
            std::vector<ENote> nv = S.cn;
            nv[S.hdrag].hold = S.hdrag_len >= 1.0 ? S.hdrag_len : 0.0;   // (dragged back onto its head: a tap)
            char m[96];
            if (nv[S.hdrag].hold > 0.0) snprintf(m, sizeof m, "hold set to %.0f ms", nv[S.hdrag].hold);
            else snprintf(m, sizeof m, "hold made a tap");
            notes_set(nv, m);
        }
        S.hdrag = -1;
    } else if (ImGui::IsItemDeactivated()) {
        if (S.ndrag && fabs(S.ndrag_d) >= 0.5) move_selected(S.ndrag_d, "selected notes moved");
        if (S.box) {
            const float bx0 = std::min(S.box0.x, io.MousePos.x), bx1 = std::max(S.box0.x, io.MousePos.x);
            const float by0 = std::min(S.box0.y, io.MousePos.y), by1 = std::max(S.box0.y, io.MousePos.y);
            for (const RowView &r : rows)
                for (int i = 0, n = row_n(r); i < n; i++) {
                    double ms;
                    int l;
                    bool s;
                    row_note(r, i, &ms, &l, &s);
                    const float x = X(ms), ly = r.y + l * r.lane_h;
                    if (x >= bx0 && x <= bx1 && ly + r.lane_h >= by0 && ly <= by1 && in_view(r, ly + r.lane_h * 0.5F)) set_sel(r, i, true);
                }
        }
        S.ndrag = S.box = false, S.ndrag_d = 0.0;
    }
    if (rows_hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !S.paste_mode && (double)SDL_GetTicks() / 1000.0 - S.paste_t > 0.6) {   // a double-click on the chart's lanes adds a note there
        const RowView &r = rows[0];
        int ri, ni;
        hit(io.MousePos, &ri, &ni);
        if (ri < 0 && io.MousePos.y >= r.y && io.MousePos.y < r.y + r.lane_h * RH_LANES) {
            double ms = MS(io.MousePos.x);
            if (S.comb_div > 0) ms = rh_grid_snap(S.beats.data(), (s32)S.beats.size(), S.comb_div, ms);
            std::vector<ENote> nv = S.cn;
            if (note_add_unique(nv, std::max(0.0, ms), (int)((io.MousePos.y - r.y) / r.lane_h))) notes_set(nv, "note added");
        }
    }
    if (rows_hov && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && S.paste_mode) S.paste_mode = false, say("paste cancelled");
    else if (rows_hov && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {   // right-click deletes a chart or proposal note
        int ri, ni;
        hit(io.MousePos, &ri, &ni);
        if (ri >= 0 && rows[ri].kind == 0) {
            std::vector<ENote> nv = S.cn;
            nv.erase(nv.begin() + ni);
            notes_set(nv, "note deleted");
        } else if (ri >= 0 && rows[ri].kind == 1)
            S.pn.erase(S.pn.begin() + ni);
    }
    // the view: the wheel zooms about the mouse, shift + wheel scrolls; over the labels, the wheel scrolls the takes; over the takes'
    // area, shift + wheel scrolls them (macOS sends a shifted wheel as a horizontal one: either is taken)
    const bool label_hov = io.MousePos.x >= p0.x && io.MousePos.x < x0 && io.MousePos.y >= rows_top && io.MousePos.y < bot && ImGui::IsWindowHovered();
    const bool takes_hov = io.MousePos.x >= p0.x && io.MousePos.x < sb_x + kTakesSbW && io.MousePos.y >= takes_top && io.MousePos.y < bot && ImGui::IsWindowHovered();
    const bool vscroll = takes_hov && io.KeyShift;
    if (label_hov && !io.KeyShift && io.MouseWheel != 0.0F) S.rows_scroll -= io.MouseWheel * 40.0F;
    if (vscroll) S.rows_scroll -= (io.MouseWheel != 0.0F ? io.MouseWheel : io.MouseWheelH) * 40.0F;
    S.rows_scroll = std::max(0.0F, std::min(max_scroll, S.rows_scroll));
    if (rows_hov || top_hov || secs_hov || areas_hov) {
        const double at = MS(io.MousePos.x);
        if (io.MouseWheel != 0.0F && !io.KeyShift) {
            S.span = std::max(300.0, std::min(S.song_ms + 2000.0, S.span * pow(0.85, io.MouseWheel)));
            S.view0 = at - (io.MousePos.x - x0) / W * S.span;
        }
        const float h = vscroll ? 0.0F : io.KeyShift ? io.MouseWheel : io.MouseWheelH;
        if (h != 0.0F) S.view0 -= h * S.span * 0.1;
        if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) S.view0 -= io.MouseDelta.x / W * S.span;
    }
    const double play = pos_now();
    if (S.follow && S.playing && !S.ndrag && (play < S.view0 || play > S.view0 + S.span * 0.85)) S.view0 = play - S.span * 0.15;
    S.view0 = std::max(std::min(-S.span * 0.5, -(double)S.lead_ms - S.span * 0.05), std::min(S.song_ms - S.span * 0.5, S.view0));

    // --- drawing
    ImGui::PushClipRect(p0, ImVec2(p0.x + sz.x, bot), true);   // (ImGui's, not the draw list's: the take rows' widgets are clipped to their area too)
    dl->AddRectFilled(p0, ImVec2(p0.x + sz.x, bot), IM_COL32(12, 13, 20, 255));
    dl->AddRectFilled(ImVec2(x0, top), ImVec2(x0 + W, top + ruler_h), IM_COL32(26, 29, 42, 255));
    {   // the ruler's seconds
        static const double kSteps[] = { 100, 250, 500, 1000, 2000, 5000, 10000, 30000, 60000 };
        double step = kSteps[0];
        for (double st : kSteps)
            if (st / S.span * W >= 70.0) {
                step = st;
                break;
            }
        for (double t = floor(S.view0 / step) * step; t <= S.view0 + S.span; t += step) {
            if (t < S.view0 || t < t_min() - 0.5) continue;
            const float x = X(t);
            const bool neg = t < -0.5;   // (the lead-in: "-0:02", dimmer)
            const ImU32 col = neg ? IM_COL32(200, 150, 120, 220) : IM_COL32(160, 170, 200, 255);
            dl->AddLine(ImVec2(x, top + ruler_h - 6.0F), ImVec2(x, top + ruler_h), col);
            char b[24];
            const double a = fabs(t);
            if (step >= 1000.0) snprintf(b, sizeof b, "%s%d:%02d", neg ? "-" : "", (int)(a / 60000.0), (int)fmod(a / 1000.0 + 0.0005, 60.0));
            else snprintf(b, sizeof b, "%.2f", t / 1000.0);
            dl->AddText(ImVec2(x + 3.0F, top + 3.0F), col, b);
        }
    }
    wave_draw(dl, 1, x0, W, top + ruler_h + 2.0F, top + ruler_h + wave_h, S.view0, S.span, false);   // the waveform, as the view setting draws it
    // the beat map through everything (bars brighter)
    const int per_bar = S.chart->per_bar > 0 ? S.chart->per_bar : 4;
    for (size_t k = 0; k < S.beats.size(); k++) {
        const float x = X(S.beats[k]);
        if (x < x0 || x > x0 + W) continue;
        const bool bar = k % (size_t)per_bar == 0;
        dl->AddLine(ImVec2(x, top + ruler_h), ImVec2(x, bot), bar ? IM_COL32(110, 200, 230, 120) : IM_COL32(110, 200, 230, 45), bar ? 1.5F : 1.0F);
        if (S.comb_div > 1 && k + 1 < S.beats.size())   // the grid's subdivisions, faint
            for (int j = 1; j < S.comb_div; j++) {
                const float xs = X(S.beats[k] + (S.beats[k + 1] - S.beats[k]) * j / S.comb_div);
                dl->AddLine(ImVec2(xs, rows_top), ImVec2(xs, bot), IM_COL32(110, 200, 230, 20));
            }
    }
    {   // the section notes' row: its label, a band a note (the selected one's span shaded down through the rows), the one being drawn
        dl->AddRectFilled(ImVec2(p0.x, secs_top), ImVec2(x0 + W, secs_top + secs_h), IM_COL32(28, 26, 44, 255));
        char lab[64];
        snprintf(lab, sizeof lab, "NOTES  %d%s", (int)S.secs.size(), S.secs_bad ? "  (unreadable)" : S.secs_dirty ? "  (unsaved)" : "");
        dl->AddText(ImVec2(p0.x + 6.0F, secs_top + 2.0F), S.secs_bad ? IM_COL32(255, 120, 110, 255) : IM_COL32(200, 185, 255, 255), lab);
        if (S.secs.empty() && S.sec_mode != 3)
            dl->AddText(ImVec2(x0 + 8.0F, secs_top + 2.0F), IM_COL32(150, 140, 190, 150), "drag here to note a section of the song (or N at the playhead / over the selected notes)");
        auto band = [&](double a, double b, float y0, float y1, const std::string *text, bool sel, bool live) {
            const float bx0 = X(a), bx1 = b > a ? std::max(X(b), bx0 + 4.0F) : bx0;
            const float lim = x0 + W;
            if (b > a) {
                const float c0 = std::max(bx0, x0), c1 = std::min(bx1, lim);
                if (c1 >= c0) {
                    dl->AddRectFilled(ImVec2(c0, y0), ImVec2(c1, y1), live ? IM_COL32(150, 200, 255, 90) : sel ? IM_COL32(160, 130, 245, 175) : IM_COL32(120, 95, 205, 120), 3.0F);
                    dl->AddRect(ImVec2(c0, y0), ImVec2(c1, y1), sel ? IM_COL32(255, 255, 255, 235) : IM_COL32(185, 160, 255, 200), 3.0F, 0, sel ? 2.0F : 1.0F);
                }
            } else if (bx0 >= x0 - 2.0F && bx0 <= lim + 2.0F) {   // a point: a flag
                dl->AddLine(ImVec2(bx0, y0), ImVec2(bx0, y1), sel ? IM_COL32(255, 255, 255, 255) : IM_COL32(200, 175, 255, 255), 2.0F);
                dl->AddTriangleFilled(ImVec2(bx0, y0), ImVec2(bx0 + 7.0F, y0 + 4.0F), ImVec2(bx0, y0 + 8.0F), sel ? IM_COL32(255, 255, 255, 255) : IM_COL32(200, 175, 255, 255));
            }
            if (!text || text->empty()) return;
            const size_t nl = text->find('\n');
            std::string first = text->substr(0, nl);
            if (nl != std::string::npos) first += " ...";
            const float tx0 = std::max(x0, b > a ? bx0 + 4.0F : bx0 + 9.0F), tx1 = std::min(lim, b > a ? bx1 - 3.0F : bx0 + 160.0F);
            if (tx1 - tx0 < 6.0F) return;
            dl->PushClipRect(ImVec2(tx0, y0), ImVec2(tx1, y1), true);
            dl->AddText(ImVec2(tx0, y0 + 0.5F), IM_COL32(245, 240, 255, 255), first.c_str());
            dl->PopClipRect();
        };
        dl->PushClipRect(ImVec2(x0, secs_top), ImVec2(x0 + W, secs_top + secs_h), true);
        for (int i = 0; i < (int)sl.size(); i++) {
            float y0, y1;
            sec_rect(i, &y0, &y1);
            band(sl[i].a, sl[i].b, y0, y1, &S.secs[i].text, i == S.sec_sel, false);
        }
        if (S.sec_mode == 3 && S.sec_moved) band(S.sec_a, S.sec_b, secs_top + 2.0F, secs_top + sub_h, nullptr, true, true);
        dl->PopClipRect();
        // the selected (or the drawn) span through the waveform and the rows, faint
        double ha = 0.0, hb = -1.0;
        if (S.sec_mode == 3 && S.sec_moved) ha = S.sec_a, hb = S.sec_b;
        else if (S.sec_sel >= 0 && S.sec_sel < (int)sl.size()) ha = sl[S.sec_sel].a, hb = sl[S.sec_sel].b;
        if (hb > ha) {
            const float c0 = std::max(x0, X(ha)), c1 = std::min(x0 + W, X(hb));
            if (c1 > c0) {
                dl->AddRectFilled(ImVec2(c0, top + ruler_h), ImVec2(c1, secs_top), IM_COL32(170, 140, 255, 28));
                dl->AddRectFilled(ImVec2(c0, rows_top), ImVec2(c1, bot), IM_COL32(170, 140, 255, 18));
            }
        }
    }
    {   // the contest areas' row: a band a span, F (finalize) and B (blow) markers joined by a line; amber: a warning, red: an error
        dl->AddRectFilled(ImVec2(p0.x, areas_top), ImVec2(x0 + W, areas_top + areas_h), IM_COL32(34, 22, 40, 255));
        char lab[64];
        snprintf(lab, sizeof lab, "CONTESTS  %d%s", (int)S.areas.size(), S.areas_dirty ? "  (unsaved)" : "");
        dl->AddText(ImVec2(p0.x + 6.0F, areas_top + 3.0F), IM_COL32(255, 170, 240, 255), lab);
        if (S.areas.empty() && S.ar_mode != 5)
            dl->AddText(ImVec2(x0 + 8.0F, areas_top + 3.0F), IM_COL32(190, 140, 190, 150), "drag here to add a contest area (its score finalized at its end, the winner's critical blow after it)");
        dl->PushClipRect(ImVec2(x0, areas_top), ImVec2(x0 + W, areas_top + areas_h), true);
        auto draw_area = [&](const RhContest &a, int i, bool sel, bool live) {
            bool warn = false;
            const char *e = i >= 0 ? area_problem(i, &warn) : rh_contest_check(&a, RH_CONTEST_GAP_MS, &warn);
            const float y0 = areas_top + 2.0F, y1 = areas_top + areas_h - 2.0F, ym = (y0 + y1) * 0.5F;
            const float xs = X(a.start_ms), xe = std::max(X(a.end_ms), xs + 3.0F), xf = X(a.finalize_ms), xb = X(a.blow_ms);
            const ImU32 fill = live ? IM_COL32(255, 150, 230, 80) : sel ? IM_COL32(230, 110, 210, 170) : IM_COL32(180, 80, 170, 120);
            const ImU32 edge = e ? IM_COL32(255, 90, 80, 255) : warn ? IM_COL32(255, 190, 70, 255) : sel ? IM_COL32(255, 255, 255, 235) : IM_COL32(255, 160, 235, 210);
            dl->AddRectFilled(ImVec2(xs, y0), ImVec2(xe, y1), fill, 3.0F);
            dl->AddRect(ImVec2(xs, y0), ImVec2(xe, y1), edge, 3.0F, 0, sel || e || warn ? 2.0F : 1.0F);
            dl->AddLine(ImVec2(xf, ym), ImVec2(xb, ym), edge, 1.5F);   // (finalize to blow)
            dl->AddLine(ImVec2(xf, y0 - 1.0F), ImVec2(xf, y1 + 1.0F), IM_COL32(255, 255, 255, 255), 2.0F);
            dl->AddQuadFilled(ImVec2(xf, ym - 5.0F), ImVec2(xf + 5.0F, ym), ImVec2(xf, ym + 5.0F), ImVec2(xf - 5.0F, ym), IM_COL32(255, 255, 255, 255));
            dl->AddText(ImVec2(xf + 6.0F, y0), IM_COL32(255, 255, 255, 220), "F");
            const ImU32 bc = e ? IM_COL32(255, 90, 80, 255) : warn ? IM_COL32(255, 190, 70, 255) : IM_COL32(255, 228, 90, 255);
            dl->AddTriangleFilled(ImVec2(xb - 6.0F, y0), ImVec2(xb + 6.0F, y0), ImVec2(xb, y1), bc);   // (the blow: a wedge down onto its tick)
            dl->AddText(ImVec2(xb + 7.0F, y0), bc, a.ko ? "B  KO" : "B");
            char t[96];
            snprintf(t, sizeof t, "CONTEST %d%s", i >= 0 ? i + 1 : (int)S.areas.size() + 1, e ? "  (error)" : warn ? "  (warning)" : "");
            if (xf - xs > 70.0F) dl->AddText(ImVec2(xs + 4.0F, y0 + 0.5F), IM_COL32(255, 240, 255, 255), t);
        };
        for (int i = 0; i < (int)S.areas.size(); i++)
            if (!(i == S.ar_drag && S.ar_moved)) draw_area(S.areas[i], i, i == S.ar_sel, false);
        if (S.ar_moved && (S.ar_mode == 5 || S.ar_drag >= 0)) draw_area(S.ar_cur, S.ar_mode == 5 ? -1 : -1, true, true);
        dl->PopClipRect();
        if (S.ar_sel >= 0 && S.ar_sel < (int)S.areas.size()) {   // (the selected area through the rows, faint; its blow a line)
            const RhContest &a = S.areas[S.ar_sel];
            const float c0 = std::max(x0, X(a.start_ms)), c1 = std::min(x0 + W, X(a.finalize_ms)), xb = X(a.blow_ms);
            if (c1 > c0) dl->AddRectFilled(ImVec2(c0, rows_top), ImVec2(c1, bot), IM_COL32(255, 120, 230, 16));
            if (xb >= x0 && xb <= x0 + W) dl->AddLine(ImVec2(xb, rows_top), ImVec2(xb, bot), IM_COL32(255, 228, 90, 90), 1.5F);
        }
    }
    // the rows
    ImGui::PushClipRect(ImVec2(p0.x, rows_top), ImVec2(p0.x + sz.x, bot), true);
    for (const RowView &r : rows) {
        const float h = r.lane_h * RH_LANES;
        const float cy0 = r.kind >= 3 ? takes_top : rows_top, cy1 = r.kind >= 3 ? bot : takes_top;   // (the pinned rows, or the takes' area)
        if (r.y > cy1 || r.y + h < cy0) continue;
        ImGui::PushClipRect(ImVec2(p0.x, cy0), ImVec2(p0.x + sz.x, cy1), true);
        if (r.kind == 4) {   // the "Collapsed" group's header: a strip, its arrow, the count
            const bool hot = ImGui::IsMouseHoveringRect(ImVec2(p0.x, r.y), ImVec2(x0 + W, r.y + h)) && takes_hov;
            dl->AddRectFilled(ImVec2(p0.x, r.y), ImVec2(x0 + W, r.y + h), hot ? IM_COL32(50, 46, 66, 255) : IM_COL32(36, 33, 48, 255), 3.0F);
            const float ax = p0.x + 9.0F, ay = r.y + h * 0.5F;
            if (S.coll_open) dl->AddTriangleFilled(ImVec2(ax - 5.0F, ay - 3.0F), ImVec2(ax + 5.0F, ay - 3.0F), ImVec2(ax, ay + 4.0F), IM_COL32(200, 190, 235, 255));
            else dl->AddTriangleFilled(ImVec2(ax - 3.0F, ay - 5.0F), ImVec2(ax - 3.0F, ay + 5.0F), ImVec2(ax + 4.0F, ay), IM_COL32(200, 190, 235, 255));
            char lab[160];
            snprintf(lab, sizeof lab, "Collapsed (%d)   %s", ncoll, S.coll_open ? "click to hide them" : "click to show them");
            const float ty = r.y + (h - ImGui::GetFontSize()) * 0.5F, tw = ImGui::CalcTextSize(lab).x;
            dl->AddText(ImVec2(p0.x + 22.0F, ty), IM_COL32(200, 190, 235, 255), lab);
            if (ncoll_use) {
                snprintf(lab, sizeof lab, "(%d of them ticked: Combine reads %s)", ncoll_use, ncoll_use == 1 ? "it" : "them");
                dl->AddText(ImVec2(p0.x + 22.0F + tw + 24.0F, ty), IM_COL32(255, 190, 110, 230), lab);
            }
            ImGui::PopClipRect();
            continue;
        }
        const bool folded = r.kind == 3 && S.takes[r.take].collapsed;   // (a take of the "Collapsed" group, shown expanded)
        const ImU32 bg = r.kind == 0 ? IM_COL32(30, 34, 52, 255) : r.kind == 1 ? IM_COL32(52, 40, 22, 255) : r.kind == 2 ? IM_COL32(56, 20, 24, 255) : folded ? IM_COL32(30, 27, 40, 255) : IM_COL32(22, 24, 34, 255);
        dl->AddRectFilled(ImVec2(p0.x, r.y), ImVec2(x0 + W, r.y + h), bg);
        for (int l = 0; l < RH_LANES; l++) {
            const float ly = r.y + l * r.lane_h;
            if (l & 1) dl->AddRectFilled(ImVec2(x0, ly), ImVec2(x0 + W, ly + r.lane_h), IM_COL32(255, 255, 255, 8));
            if (r.kind == 0 || r.kind == 1) {
                const ImU32 c = kLaneCol[l];
                dl->AddText(nullptr, std::min(13.0F, r.lane_h), ImVec2(x0 - 52.0F, ly - 1.0F), (c & 0x00FFFFFF) | (r.kind == 0 ? 0xE0000000 : 0x90000000), rh_lane_name(l));
            }
        }
        // the label
        char lab[160];
        bool use_box = false;
        if (r.kind == 0) snprintf(lab, sizeof lab, "CHART\n%d notes%s", (int)S.cn.size(), S.notes_dirty ? "\n(unsaved)" : "");
        else if (r.kind == 1) snprintf(lab, sizeof lab, "PROPOSAL\n%d notes", (int)S.pn.size());
        else if (r.kind == 2) snprintf(lab, sizeof lab, "REC take %d\n%.2fx  %d hits", (int)S.rec_take.id, (double)S.rec_take.speed, (int)S.rec_take.n);
        else {
            const RhTake &t = S.takes[r.take].t;
            snprintf(lab, sizeof lab, "Take %d  %.2fx%s\n%d hits\n%.16s", (int)t.id, (double)t.speed, folded ? "  (collapsed)" : "", (int)t.n, t.date);
            use_box = true;
        }
        dl->AddText(ImVec2(p0.x + (use_box ? 26.0F : 6.0F), r.y + 2.0F),
                    r.kind == 1 ? IM_COL32(255, 200, 120, 255) : r.kind == 2 ? IM_COL32(255, 120, 120, 255) : folded ? IM_COL32(175, 168, 205, 255) : IM_COL32(205, 212, 235, 255), lab);
        if (use_box) {   // (clipped to the takes' area, the mouse too)
            TakeRow &tr = S.takes[r.take];
            ImGui::SetCursorScreenPos(ImVec2(p0.x + 3.0F, r.y + 1.0F));
            ImGui::PushID(r.take);
            ImGui::Checkbox("##use", &tr.use);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Combine reads this take");
            ImGui::SetCursorScreenPos(ImVec2(p0.x + 3.0F, r.y + 27.0F));   // the collapse button: into the "Collapsed" group, or back out
            if (ImGui::ArrowButton("##fold", folded ? ImGuiDir_Up : ImGuiDir_Down)) take_collapse(r.take, !folded);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip(folded ? "back with the takes" : "collapse: into the \"Collapsed\" group under the takes (click its header to show them)");
            ImGui::SetCursorScreenPos(ImVec2(p0.x + 26.0F, r.y + 2.0F));
            ImGui::InvisibleButton("##lab", ImVec2(x0 - p0.x - 80.0F, h - 4.0F));
            if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {   // the label: every note of the take selected (shift: added)
                if (!io.KeyShift) clear_sel();
                std::fill(tr.sel.begin(), tr.sel.end(), 1);
            }
            if (ImGui::BeginPopupContextItem("##takemenu")) {
                char sl[96];
                snprintf(sl, sizeof sl, "Shift this take... (recorded at latency %.0f ms)", (double)tr.t.latency_ms);
                if (ImGui::MenuItem(sl, nullptr, false, !S.rec && !S.lv_on)) shift_open((int)tr.t.id);
                if (ImGui::MenuItem("Delete this take (its file)")) {
                    remove(tr.file.c_str());
                    char m[96];
                    snprintf(m, sizeof m, "take %d deleted", (int)tr.t.id);
                    rh_take_free(&tr.t);
                    S.takes.erase(S.takes.begin() + r.take);
                    takes_state_save();   // (a collapsed one's number out of state.toml: a new take may get it)
                    say(m);
                    ImGui::EndPopup();
                    ImGui::PopID();
                    ImGui::PopClipRect();
                    break;
                }
                ImGui::EndPopup();
            }
            ImGui::PopID();
        }
        // the notes
        const bool dim = r.kind == 3 && !S.takes[r.take].use;
        for (int i = 0, n = row_n(r); i < n; i++) {
            double ms;
            int l;
            bool s;
            row_note(r, i, &ms, &l, &s);
            if (s && S.ndrag && (r.kind == 0 || r.kind == 1)) ms += S.ndrag_d;
            const float x = X(ms);
            if (x < x0 - 6.0F || x > x0 + W + 6.0F) continue;
            const float ly = r.y + l * r.lane_h, hw = r.kind == 0 ? 4.0F : 3.0F;
            ImU32 c = kLaneCol[l];
            if (dim) c = (c & 0x00FFFFFF) | 0x50000000;
            const double hold = r.kind == 3 ? S.takes[r.take].t.note[i].hold_ms : r.kind == 2 ? S.rec_take.note[i].hold_ms : 0.0;
            if (hold > 0.0) {   // how long it was held: a lighter bar in its lane's colour from the press to the release (fainter under the hold threshold)
                const float hx1 = std::min(x0 + W, X(ms + hold));
                const bool over = hold >= (double)S.hold_min && rh_lane_holdable(l);
                if (hx1 > x + hw)
                    dl->AddRectFilled(ImVec2(x + hw, ly + 1.5F), ImVec2(hx1, ly + r.lane_h - 1.5F), (c & 0x00FFFFFF) | (dim ? 0x28000000 : over ? 0x80000000 : 0x40000000), 1.0F);
            }
            const double nhold = r.kind == 0 ? (S.hdrag == i ? S.hdrag_len : S.cn[i].hold) : r.kind == 1 ? S.pn[i].hold : 0.0;
            if (nhold > 0.0) {   // a hold note: a solid bar to its end, the end a handle (the chart's: drag it)
                const float hx1 = X(ms + nhold), cl = std::min(x0 + W, hx1);
                const float m = r.lane_h * 0.22F;
                if (cl > x + hw) dl->AddRectFilled(ImVec2(x + hw - 1.0F, ly + m), ImVec2(cl, ly + r.lane_h - m), (c & 0x00FFFFFF) | 0xC0000000, 1.0F);
                if (hx1 <= x0 + W) {
                    const bool hot = r.kind == 0 && (S.hdrag == i || hold_hov == i);
                    dl->AddRectFilled(ImVec2(hx1 - (hot ? 2.5F : 1.5F), ly + 1.0F), ImVec2(hx1 + (hot ? 2.5F : 1.5F), ly + r.lane_h - 1.0F), hot ? IM_COL32(255, 255, 255, 255) : c, 1.0F);
                }
                if (s) dl->AddRect(ImVec2(x + hw, ly + m - 1.0F), ImVec2(cl, ly + r.lane_h - m + 1.0F), IM_COL32(255, 255, 255, 160), 1.0F, 0, 1.0F);
            }
            dl->AddRectFilled(ImVec2(x - hw, ly + 1.0F), ImVec2(x + hw, ly + r.lane_h - 1.0F), c, 1.5F);
            if (s) dl->AddRect(ImVec2(x - hw - 2.0F, ly - 1.0F), ImVec2(x + hw + 2.0F, ly + r.lane_h + 1.0F), IM_COL32(255, 255, 255, 255), 2.0F, 0, 2.0F);
        }
        if (r.kind == 2 && S.playing) {   // the holds still going while recording: to the playhead
            const double now = rh_take_song_ms(play, S.rec_take.latency_ms, S.rec_take.speed);
            for (const RecPad &rp : S.pads)
                for (int l = 0; l < RH_LANES; l++)
                    if (rp.on && RH_MS_SET(rp.det.hold_from[l]) && now > rp.det.hold_from[l]) {
                        const float ly = r.y + l * r.lane_h, hx0 = std::max(x0, X(rp.det.hold_from[l]) + 3.0F), hx1 = std::min(x0 + W, X(now));
                        if (hx1 > hx0) dl->AddRectFilled(ImVec2(hx0, ly + 1.5F), ImVec2(hx1, ly + r.lane_h - 1.5F), (kLaneCol[l] & 0x00FFFFFF) | 0x70000000, 1.0F);
                    }
        }
        if (r.kind == 0)   // the [[note]] tables' notes (whiff spans): shown, not edited
            for (const RhNoteDef &d : S.tn) {
                const float x = X(d.ms), ly = r.y + d.lane * r.lane_h;
                dl->AddRect(ImVec2(x - 4.0F, ly + 1.0F), ImVec2(x + 4.0F, ly + r.lane_h - 1.0F), kLaneCol[d.lane], 1.5F);
            }
        if (r.kind == 0 && S.paste_mode)   // paste mode's ghost: the clipboard where it would land, outlined
            for (const ENote &e : S.clip) {
                const double ms = S.paste_at + e.ms;
                const float x = X(ms), ly = r.y + e.lane * r.lane_h;
                if (x < x0 - 6.0F || x > x0 + W + 6.0F) continue;
                const ImU32 c = kLaneCol[e.lane] & 0x00FFFFFF;
                if (e.hold > 0.0) {
                    const float cl = std::min(x0 + W, X(ms + e.hold)), m = r.lane_h * 0.22F;
                    if (cl > x + 4.0F) dl->AddRectFilled(ImVec2(x + 4.0F, ly + m), ImVec2(cl, ly + r.lane_h - m), c | 0x50000000, 1.0F);   // (from the ghost's edge: not under it, both see-through)
                }
                dl->AddRectFilled(ImVec2(x - 4.0F, ly + 1.0F), ImVec2(x + 4.0F, ly + r.lane_h - 1.0F), c | 0x60000000, 1.5F);
                dl->AddRect(ImVec2(x - 5.0F, ly), ImVec2(x + 5.0F, ly + r.lane_h), IM_COL32(255, 255, 255, 200), 1.5F, 0, 1.5F);
            }
        dl->AddLine(ImVec2(p0.x, r.y + h + 1.0F), ImVec2(x0 + W, r.y + h + 1.0F), IM_COL32(60, 66, 90, 255));
        ImGui::PopClipRect();
    }
    ImGui::PopClipRect();
    {   // the lead-in (song time before 0, over the rows): tinted, no waveform; the song's start a clear line through every row
        const float z = X(0.0), l = std::max(x0, X(t_min()));
        if (z > x0) {
            if (z > l) dl->AddRectFilled(ImVec2(l, top + ruler_h), ImVec2(std::min(z, x0 + W), bot), IM_COL32(120, 60, 30, 45));
            if (l > x0 + 1.0F) dl->AddRectFilled(ImVec2(x0, top + ruler_h), ImVec2(l, bot), IM_COL32(0, 0, 0, 130));   // (before the lead-in: out of reach)
            if (z > l + 60.0F) dl->AddText(ImVec2(l + 6.0F, top + ruler_h + 4.0F), IM_COL32(230, 175, 130, 220), "lead-in");
        }
        if (z >= x0 && z <= x0 + W) {
            dl->AddLine(ImVec2(z, top), ImVec2(z, bot), IM_COL32(255, 200, 90, 210), 1.5F);
            dl->AddText(ImVec2(z + 3.0F, top + ruler_h + 4.0F), IM_COL32(255, 210, 120, 230), "0:00 song");
        }
    }
    if (S.paste_mode) {   // where paste mode's first note lands: a dashed line through the rows, and what a click does
        const float px = X(S.paste_at);
        if (px >= x0 && px <= x0 + W) {
            dashed_vline(dl, px, top + ruler_h, bot, IM_COL32(255, 255, 255, 170));
            char b[96];
            snprintf(b, sizeof b, "paste %d at %s", (int)S.clip.size(), fmt_ms(S.paste_at).c_str());
            dl->AddText(ImVec2(px + 5.0F, top + ruler_h + 2.0F), IM_COL32(255, 255, 255, 230), b);
        }
    }
    // the takes' scrollbar
    if (max_scroll > 0.0F && area_h > 30.0F) {
        const float ty = takes_top + (area_h - thumb_h) * (S.rows_scroll / max_scroll);
        const bool hot = ImGui::IsMouseHoveringRect(ImVec2(sb_x, takes_top), ImVec2(sb_x + kTakesSbW, bot)) || sb_act;
        dl->AddRectFilled(ImVec2(sb_x + 2.0F, takes_top), ImVec2(sb_x + kTakesSbW - 2.0F, bot), IM_COL32(30, 33, 46, 255), 4.0F);
        dl->AddRectFilled(ImVec2(sb_x + 2.0F, ty), ImVec2(sb_x + kTakesSbW - 2.0F, ty + thumb_h), hot ? IM_COL32(150, 160, 200, 255) : IM_COL32(95, 104, 140, 255), 4.0F);
    }
    if (S.box && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0F)) {
        dl->AddRectFilled(S.box0, io.MousePos, IM_COL32(120, 170, 255, 40));
        dl->AddRect(S.box0, io.MousePos, IM_COL32(120, 170, 255, 200));
    }
    // the playhead
    const float px = X(play);
    if (px >= x0 && px <= x0 + W) {
        dl->AddLine(ImVec2(px, top), ImVec2(px, bot), S.rec ? IM_COL32(255, 80, 80, 255) : IM_COL32(255, 255, 255, 230), 2.0F);
        dl->AddTriangleFilled(ImVec2(px - 7.0F, top), ImVec2(px + 7.0F, top), ImVec2(px, top + 9.0F), S.rec ? IM_COL32(255, 80, 80, 255) : IM_COL32(255, 255, 255, 255));
        if (top_act) {   // (a scrub: its step beside the playhead)
            char b[48];
            snprintf(b, sizeof b, "%s  step %s", fmt_ms(play).c_str(), rh_scrub_step_name(scrub_step()));
            const ImVec2 ts = ImGui::CalcTextSize(b);
            dl->AddRectFilled(ImVec2(px + 9.0F, top + 1.0F), ImVec2(px + 13.0F + ts.x, top + 3.0F + ts.y), IM_COL32(255, 255, 255, 235), 3.0F);
            dl->AddText(ImVec2(px + 11.0F, top + 2.0F), IM_COL32(10, 10, 20, 255), b);
        }
    }
    // a tooltip for the section note under the mouse: its span and its whole text
    if (secs_hov && S.sec_mode < 0 && !ImGui::IsPopupOpen("##secmenu")) {
        int mode = 0;
        const int i = sec_hit(io.MousePos, &mode);
        if (i >= 0) {
            const Sect &e = S.secs[i];
            ImGui::BeginTooltip();
            if (e.b > e.a) ImGui::TextDisabled("%s - %s  (%.2f s)", fmt_ms(e.a).c_str(), fmt_ms(e.b).c_str(), (e.b - e.a) / 1000.0);
            else ImGui::TextDisabled("%s", fmt_ms(e.a).c_str());
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 30.0F);
            ImGui::TextUnformatted(e.text.empty() ? "(no text)" : e.text.c_str());
            ImGui::PopTextWrapPos();
            ImGui::TextDisabled("click: seek  P: play it  drag: move (edges: resize)  double-click / E: edit  right-click: menu");
            ImGui::EndTooltip();
        }
    }
    // a tooltip for the note under the mouse
    if (rows_hov && !S.box && !S.ndrag) {
        int ri, ni;
        hit(io.MousePos, &ri, &ni);
        if (ri >= 0) {
            double ms;
            int l;
            bool s;
            row_note(rows[ri], ni, &ms, &l, &s);
            const char *src = rows[ri].kind == 0 ? "chart" : rows[ri].kind == 1 ? "proposal" : rows[ri].kind == 2 ? "recording" : "take";
            const double hold = rows[ri].kind == 3 ? S.takes[rows[ri].take].t.note[ni].hold_ms : rows[ri].kind == 2 ? S.rec_take.note[ni].hold_ms : 0.0;
            const double nhold = rows[ri].kind == 0 ? S.cn[ni].hold : rows[ri].kind == 1 ? S.pn[ni].hold : 0.0;
            char hb[96] = "";
            if (hold > 0.0)
                snprintf(hb, sizeof hb, "  held %.0f ms%s%s", hold, rh_lane_holdable(l) ? (hold >= (double)S.hold_min ? " (a hold in the chart)" : " (a tap in the chart)") : "",
                     rows[ri].kind == 3 && rh_take_linked(&S.takes[rows[ri].take].t, ni) ? ", up to the next flick" : "");
            else if (nhold > 0.0) snprintf(hb, sizeof hb, "  HOLD %.0f ms", nhold);
            ImGui::SetTooltip("%s  %s%s  (%s%s)%s", rh_lane_name(l), fmt_ms(ms).c_str(), ms < 0.0 ? " (the lead-in: not picked into the chart)" : "", src,
                              rows[ri].kind == 3 ? (" " + std::to_string((int)S.takes[rows[ri].take].t.id)).c_str() : "", hb);
        }
    }
    ImGui::PopClipRect();
}

// --- the takes screen's preview -----------------------------------------------------------------------------------------------
// The chart's notes (the takes screen's, as edited; scenes not needed) played as a rhythm level: the song at the preview's speed (1.0x by
// default), the rhythm mode's highway (timingtest_draw_highway_grid with the beat map's lines), every pad's hits (time-stamped: pad_sample)
// judged by the rhythm mode's judge (RhPlay: the timing test's windows), a live count of the judgments and the combo. Pausing, or the song or
// the chart ending, shows the report (rh_play_report): resume, restart, or back to the takes (the chart untouched).

// --- the preview's fight ---
// The takes PREVIEW with the fight on: the app's local match (RhStudioMatch fight_*) of the two fighters picked, its conductor given the chart's
// notes from where the preview starts as targets (rhythmfight.h list mode: notes closer than the gap merged), the match stepped to the song's
// render position, so each target's contact (and its hit sound) lands on its note's time. It loads when a preview starts (the song waits for it)
// and ends with the preview.

void fight_stop()
{
    if (S.fight_on && S.env.match.stop) S.env.match.stop(S.env.match.user);
    S.fight_on = S.fight_wait = S.fight_armed = false;
}

void fight_roster_load()
{
    if (!S.fight_roster.empty() || !S.env.match.fight_roster) return;
    static char ids[96][24], labels[96][24];
    const s32 n = S.env.match.fight_roster(S.env.match.user, ids, labels, 96);
    for (s32 i = 0; i < n; i++) S.fight_roster.emplace_back(ids[i], labels[i]);
}

std::string fight_label(const std::string &id)
{
    for (const auto &f : S.fight_roster)
        if (f.first == id) return f.second;
    return id;
}

// The match for the preview: started (or kept, the same fighters); false with S.fight_err when it can't be.
bool fight_ensure()
{
    if (!S.env.match.fight_start) return S.fight_err = "no match in this build", false;
    if (S.fight_on && S.fight_running[0] == S.fight_id[0] && S.fight_running[1] == S.fight_id[1] && S.env.match.fight_state(S.env.match.user) >= 0) return true;
    fight_stop();
    char err[200] = "";
    if (!S.env.match.fight_start(S.env.match.user, S.fight_id[0].c_str(), S.fight_id[1].c_str(), err, sizeof err)) return S.fight_err = err, false;
    S.fight_on = true, S.fight_err.clear();
    S.fight_running[0] = S.fight_id[0], S.fight_running[1] = S.fight_id[1];
    return true;
}

// The match is ready: the notes of the run (S.lv_chart's, from S.lv_from) become its targets, song ms S.lv_from its next step.
void fight_arm()
{
    std::vector<s32> t;
    for (s32 i = 0; S.lv_chart && i < S.lv_chart->nnote; i++) t.push_back(S.lv_chart->note[i].t);
    S.env.match.fight_arm(S.env.match.user, t.data(), (u32)t.size(), S.fight_gap, S.lv_from, S.fight_click);
    S.fight_armed = true, S.fight_wait = false;
}

// The chart as played from song ms `from`: S.chart's beat map, the notes at or after `from` (the earlier ones aren't part of the run).
void lv_build(double from)
{
    if (!S.lv_chart) S.lv_chart = (RhChart *)calloc(1, sizeof *S.lv_chart);
    if (!S.lv_play) S.lv_play = (RhPlay *)calloc(1, sizeof *S.lv_play);
    if (!S.lv_chart || !S.lv_play) return;
    memcpy(S.lv_chart, S.chart, sizeof *S.lv_chart);
    RhChart *c = S.lv_chart;
    c->nscene = 0, c->nwhiff = 0, c->nnote = 0;
    std::vector<ENote> v = S.cn;
    notes_sort(v);
    for (const ENote &e : v) {
        if (e.ms < from - 0.5 || c->nnote >= RH_NOTES) continue;
        RhNoteDef &d = c->note[c->nnote++];
        d.t = (s32)lround(e.ms * 0.06), d.ms = e.ms, d.lane = (u8)e.lane, d.src = RH_NOTE_TOP, d.whiff = -1;
        d.hold_ms = rh_lane_holdable(e.lane) ? e.hold : 0.0;
    }
    c->end = (s32)ceil(S.song_ms * 0.06);
    rh_play_init(S.lv_play, c);
    rh_play_set_dpad_padding(S.lv_play, (double)S.stick.dpad_merge_ms);
    rh_play_set_stick_link(S.lv_play, (double)S.stick.hold_link_ms);
    S.lv_from = from;
    S.lv_advanced = (s32)floor(from * 0.06) - 1;
    S.lv_ended = false;
}

// The judge up to song ms `ms`: the notes whose window passed are MISSes; at the chart's end it's finished.
void lv_advance(double ms)
{
    if (!S.lv_play || !S.lv_chart) return;
    RhFire f;
    const s32 now = (s32)floor(ms * 0.06);
    for (s32 t = S.lv_advanced + 1; t <= now; t++) rh_play_advance(S.lv_play, S.lv_chart, t, &f), S.lv_advanced = t;
    if (!S.lv_ended && (now > rh_play_last_tick(S.lv_play) || ms >= S.song_ms - 1.0)) {
        rh_play_finish(S.lv_play, now);
        S.lv_ended = true;
    }
}

void lv_report_log()
{
    RhReport r;
    rh_play_report(S.lv_play, &r);
    fprintf(stderr, "rhythm studio: preview report: grade %c, accuracy %.1f%%, %d %s, %d %s, %d %s, %d %s, %d extra, max combo %d, mean %+.1f ms "
                    "(%d early, %d late)%s\n",
            r.grade, r.accuracy, (int)r.counts[TTJ_EXCELLENT], timingtest_judgment_name(TTJ_EXCELLENT), (int)r.counts[TTJ_GREAT],
            timingtest_judgment_name(TTJ_GREAT), (int)r.counts[TTJ_GOOD], timingtest_judgment_name(TTJ_GOOD), (int)r.counts[TTJ_MISS],
            timingtest_judgment_name(TTJ_MISS), (int)r.extras, (int)r.max_combo, r.mean_ms, (int)r.early, (int)r.late, S.lv_ended ? "" : " (paused)");
    if (r.holds)
        fprintf(stderr, "rhythm studio: preview holds: %d; releases %d EXCELLENT, %d GREAT, %d GOOD (%d held past the end), %d broken, %d dropped; release mean %+.1f ms "
                        "(%d early, %d late); %d D-pad presses inside the padding\n",
                (int)r.holds, (int)r.rel_counts[TTJ_EXCELLENT], (int)r.rel_counts[TTJ_GREAT], (int)r.rel_counts[TTJ_GOOD], (int)r.rel_auto, (int)r.broken,
                (int)r.dropped, r.rel_mean_ms, (int)r.rel_early, (int)r.rel_late, (int)r.dpad_ignored);
    if (r.stick_holds)
        fprintf(stderr, "rhythm studio: preview stick holds: %d; %d kept, %d broken, %d dropped\n", (int)r.stick_holds, (int)r.stick_kept, (int)r.stick_broken,
                (int)r.stick_dropped);
    RfStats fs;
    if (S.fight_on && S.env.match.fight_stats && S.env.match.fight_stats(S.env.match.user, &fs))
        fprintf(stderr, "rhythm studio: preview fight (%s vs %s): %u notes -> %u targets (%u merged, gap %d); %u due: %u landed, %u missed; checksum misses %u\n",
                S.fight_running[0].c_str(), S.fight_running[1].c_str(), (unsigned)fs.notes, (unsigned)fs.targets, (unsigned)fs.merged, (int)fs.merge_gap, (unsigned)fs.due,
                (unsigned)fs.landed, (unsigned)fs.targets_missed, (unsigned)fs.checksum_miss);
}

void lv_start(double from)
{
    if (S.rec || !S.pcm || !S.chart) return;
    if (!S.env.audio) return say("no audio output: can't play the song", true);
    if (S.playing) pause_at(pos_now());
    if (!S.lv_on) S.lv_prev_speed = S.speed;
    from = rh_lead_start(from, (double)S.lead_ms);   // (from the song's beginning: the lead-in, the highway scrolling the first notes in)
    lv_build(from);
    if (!S.lv_play) return;
    S.lv_on = true, S.lv_report = false;
    S.speed = S.lv_speed;
    det_reset();
    S.fight_armed = false;
    if (!S.fight && S.fight_on) fight_stop();   // (the option turned off since: the match goes)
    if (S.fight && fight_ensure()) {   // the song waits for the fight's match (lv_frame starts it)
        S.fight_wait = true;
        S.pause_ms = from, S.lv_running = true;
        say("preview: loading the fight (" + fight_label(S.fight_id[0]) + " vs " + fight_label(S.fight_id[1]) + ")...");
        return;
    }
    if (S.fight) say("the fight can't run: " + S.fight_err, true);
    play_from(from);
    S.lv_running = S.playing;
    char m[160];
    snprintf(m, sizeof m, "preview: %d notes from %.1f s%s at %.2fx: play along on any pad (Space or Start pauses, Esc back)", (int)S.lv_chart->nnote, from / 1000.0,
             from < 0.0 ? " (the lead-in: the song starts at 0)" : "", (double)S.lv_speed);
    say(m);
}

void lv_pause()
{
    if (!S.lv_on) return;
    S.fight_wait = false;   // (paused while the fight loads: Resume starts the preview again)
    if (S.playing) pause_at(pos_now());
    lv_advance(S.pause_ms);
    S.lv_report = true, S.lv_running = false;
    lv_report_log();
}

void lv_resume()
{
    if (!S.lv_on || S.lv_ended) return;
    if (S.fight_on && !S.fight_armed) return lv_start(S.lv_from);   // (paused while the fight was loading: from the start)
    S.lv_report = false;
    S.speed = S.lv_speed;
    play_from(S.pause_ms);
    S.lv_running = S.playing;
}

void lv_toggle()
{
    if (S.lv_report) {
        if (S.lv_ended) lv_start(S.lv_from);
        else lv_resume();
    } else
        lv_pause();
}

void lv_back()
{
    if (S.playing) pause_at(pos_now());
    fight_stop();
    S.lv_on = S.lv_report = S.lv_running = false;
    S.speed = S.lv_prev_speed;
    say("back to the takes (the chart as it was)");
}

// Once a frame, before drawing: the judge follows the song; the song's end (pause_at from the clock) or the chart's shows the report.
void lv_frame()
{
    if (RH_MS_SET(S.lv_live_from) && S.pcm && (double)SDL_GetTicks() >= S.lv_live_at) lv_start(S.lv_live_from), S.lv_live_from = RH_MS_NONE;
    if (S.fight_on) {   // the fight's match: waiting for it, then its clock (held unless the song plays)
        const s32 st = S.env.match.fight_state(S.env.match.user);
        if (st < 0) {
            S.fight_on = S.fight_wait = S.fight_armed = false;
            if (S.lv_on && !S.playing && !S.lv_report) say("the fight's match ended", true), play_from(S.lv_from), S.lv_running = S.playing;
        } else if (S.fight_wait && st == 1) {
            fight_arm();
            if (RH_MS_SET(S.dev_fight_at)) S.pause_ms = S.dev_fight_at;   // (dev: an offline run shows the preview paused there)
            else play_from(S.lv_from), S.lv_running = S.playing;
        }
        if (S.env.match.fight_sound) S.env.match.fight_sound(S.env.match.user, S.fight_mode, S.fight_mode == RF_SND_GATE, S.gate_pre, S.gate_post, S.gate_out, S.fight_snap);   // (the mode, gate and snap, live)
        if (S.fight_armed) {
            const bool live = S.lv_on && S.playing && !S.lv_report;
            S.env.match.fight_clock(S.env.match.user, RH_MS_SET(S.dev_fight_at) ? 2 : live ? 1 : 0, RH_MS_SET(S.dev_fight_at) ? S.dev_fight_at : 0.0);
        }
    }
    static const double dev_quit = SDL_getenv("SM_RHS_LV_QUIT") ? atof(SDL_getenv("SM_RHS_LV_QUIT")) : RH_MS_NONE;   // (dev: a live preview paused at that
    if (RH_MS_SET(dev_quit) && S.lv_on && S.playing && !S.lv_report && pos_now() >= dev_quit) {                      // song ms, its report logged, then the app quits)
        lv_pause();
        SDL_Event q;
        SDL_zero(q);
        q.type = SDL_EVENT_QUIT;
        SDL_PushEvent(&q);
    }
    if (!S.lv_on || S.lv_report || !S.lv_running || S.fight_wait || RH_MS_SET(S.dev_fight_at)) return;
    if (S.playing) lv_advance(pos_now());
    if (!S.playing || S.lv_ended) {
        if (S.playing) pause_at(pos_now());
        lv_advance(S.pause_ms);
        S.lv_report = true, S.lv_running = false;
        lv_report_log();
    }
}

// A UI draw list (320 units wide: the game's HUD space) onto ImGui's, at p0, scaled.
void uidl_imgui(const UiDrawList *dl, ImDrawList *out, ImVec2 p0, float s)
{
    ImFont *font = ImGui::GetFont();
    for (s32 i = 0; i < dl->count; i++) {
        const UiCmd &c = dl->cmd[i];
        const ImU32 col = (ImU32)c.rgba;
        float t = 0.0F;
        memcpy(&t, &c.arg[0], sizeof t);
        const ImVec2 a(p0.x + c.x * s, p0.y + c.y * s);
        switch (c.kind) {
        case UI_CMD_RECT: out->AddRectFilled(a, ImVec2(a.x + c.w * s, a.y + c.h * s), col); break;
        case UI_CMD_BORDER: out->AddRect(a, ImVec2(a.x + c.w * s, a.y + c.h * s), col, 0.0F, 0, std::max(1.0F, (t > 0.0F ? t : 0.3F) * s)); break;
        case UI_CMD_LINE: out->AddLine(a, ImVec2(p0.x + c.w * s, p0.y + c.h * s), col, std::max(1.0F, (t > 0.0F ? t : 0.3F) * s)); break;
        case UI_CMD_TEXT: out->AddText(font, c.h * s * 1.3F, ImVec2(a.x, a.y - c.h * s * 0.15F), col, c.text); break;
        case UI_CMD_QUAD: {
            const float r = t * (float)M_PI / 180.0F, cs = cosf(r), sn = sinf(r), hw = c.w * 0.5F, hh = c.h * 0.5F;
            ImVec2 q[4];
            const float k[4][2] = { { -hw, -hh }, { hw, -hh }, { hw, hh }, { -hw, hh } };
            for (int j = 0; j < 4; j++) q[j] = ImVec2(a.x + (k[j][0] * cs - k[j][1] * sn) * s, a.y + (k[j][0] * sn + k[j][1] * cs) * s);
            out->AddQuadFilled(q[0], q[1], q[2], q[3], col);
            break;
        }
        case UI_CMD_TRI: {
            float x2 = 0.0F, y2 = 0.0F;
            memcpy(&x2, &c.arg[0], sizeof x2), memcpy(&y2, &c.arg[1], sizeof y2);
            // (as ui_render.c draws it: the first vertex rgba, the others arg[2] (0: rgba), and no anti-aliasing fringe of ImGui's own:
            // the shapes of engine/render/uishape.h are watertight triangles with their own feathered edge, and a fringe on every
            // triangle would blend twice along the edges they share, the seams they are built to avoid)
            const ImU32 c2 = c.arg[2] ? (ImU32)c.arg[2] : col;
            const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
            out->PrimReserve(3, 3);
            out->PrimVtx(a, uv, col);
            out->PrimVtx(ImVec2(p0.x + c.w * s, p0.y + c.h * s), uv, c2);
            out->PrimVtx(ImVec2(p0.x + x2 * s, p0.y + y2 * s), uv, c2);
            break;
        }
        default: break;
        }
    }
}

void lv_toolbar()
{
    if (ImGui::Button("< Takes (Esc)")) lv_back();
    ImGui::SameLine();
    if (ImGui::Button(S.lv_report ? (S.lv_ended ? "Play again (Space)" : "Resume (Space)") : "Pause (Space)", ImVec2(150, 0))) lv_toggle();
    ImGui::SameLine();
    if (ImGui::Button("Restart")) lv_start(S.lv_from);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(120);
    ImGui::BeginDisabled(!S.lv_report);
    ImGui::SliderFloat("##lvspeed", &S.lv_speed, 0.5F, 1.0F, "speed %.2fx");
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("the preview's speed (pause to change it)");
    ImGui::SameLine();
    if (ImGui::Checkbox("note clicks", &S.note_click)) {   // (the takes screen's setting: a tap on every chart note, with the song)
        studio_cfg_save();
        if (click_on()) click_make();
        else if (S.env.audio) app_audio_rhythm_click(S.env.audio, nullptr, 0.0);
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("a tap sound on every chart note, to compare the match's sounds and your hits with the notes");
    ImGui::SameLine();
    ImGui::Text("%s / %d:%02d", fmt_ms(pos_now()).c_str(), (int)(S.song_ms / 60000.0), (int)fmod(S.song_ms / 1000.0, 60.0));
    ImGui::SameLine(0, 14);
    ImGui::TextDisabled("latency %.0f ms   pads %d   timing %s", (double)S.latency_ms, S.npads, pads_timing());
    if (S.fight || S.fight_on) {
        ImGui::SameLine(0, 14);
        ImGui::BeginDisabled(!S.lv_report);
        fight_controls();
        ImGui::EndDisabled();
    }
}

void lv_report_panel(ImVec2 c, float s)
{
    RhReport r;
    rh_play_report(S.lv_play, &r);
    const ImVec2 sz(420.0F * std::max(1.0F, s / 3.0F), 0.0F);
    ImGui::SetNextWindowPos(c, ImGuiCond_Always, ImVec2(0.5F, 0.5F));
    ImGui::SetNextWindowSize(sz);
    ImGui::SetNextWindowBgAlpha(0.92F);
    ImGui::Begin("##lvreport", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
    ImGui::SetWindowFontScale(2.4F);
    const ImVec4 gold(1.0F, 0.88F, 0.35F, 1.0F);
    ImGui::TextColored(gold, "%c", r.grade);
    ImGui::SameLine();
    ImGui::SetWindowFontScale(1.3F);
    ImGui::Text("  %.1f %%   score %.0f\n  %s", r.accuracy, r.score, S.lv_ended ? "the end" : "paused");
    ImGui::SetWindowFontScale(1.0F);
    ImGui::Separator();
    static const ImVec4 tc[TTJ_COUNT] = { ImVec4(1, 1, 1, 1), ImVec4(0.45F, 0.95F, 1.0F, 1), ImVec4(0.5F, 1.0F, 0.5F, 1), ImVec4(1.0F, 0.85F, 0.35F, 1),
                                          ImVec4(1.0F, 0.4F, 0.35F, 1) };
    for (int k = TTJ_EXCELLENT; k <= TTJ_MISS; k++) {
        ImGui::TextColored(tc[k], "%-10s %4d", timingtest_judgment_name(k), (int)r.counts[k]);
        if (k < TTJ_MISS) ImGui::SameLine(0, 18);
    }
    ImGui::Text("notes %d (judged %d)   extra presses %d   max combo %d", (int)r.notes, (int)r.judged, (int)r.extras, (int)r.max_combo);
    ImGui::Text("timing: mean %+.1f ms (%s), mean size %.1f ms; %d early, %d late (of %d hit)", r.mean_ms,
                r.mean_ms < -1.0 ? "early" : r.mean_ms > 1.0 ? "late" : "on time", r.mean_abs_ms, (int)r.early, (int)r.late, (int)r.hit);
    if (r.holds) {   // the holds' releases (rhythm_chart.h "HOLD NOTES")
        ImGui::Text("holds %d: releases", (int)r.holds);
        for (int k = TTJ_EXCELLENT; k <= TTJ_GOOD; k++) ImGui::SameLine(), ImGui::TextColored(tc[k], "%s %d", timingtest_judgment_name(k), (int)r.rel_counts[k]);
        ImGui::SameLine(), ImGui::TextDisabled("(%d held past the end)", (int)r.rel_auto);
        ImGui::SameLine(), ImGui::TextColored(tc[TTJ_MISS], "broken %d  dropped %d", (int)r.broken, (int)r.dropped);
        ImGui::Text("release timing: mean %+.1f ms (%s), mean size %.1f ms; %d early, %d late (of %d let go in the window)", r.rel_mean_ms,
                    r.rel_mean_ms < -1.0 ? "early" : r.rel_mean_ms > 1.0 ? "late" : "on time", r.rel_mean_abs_ms, (int)r.rel_early, (int)r.rel_late, (int)r.rel_hit);
    }
    if (r.stick_holds) {   // the stick holds (rhythm_chart.h "STICK HOLDS": kept or broken, no release timing)
        ImGui::Text("stick holds %d:", (int)r.stick_holds);
        ImGui::SameLine(), ImGui::TextColored(tc[TTJ_EXCELLENT], "kept %d", (int)r.stick_kept);
        ImGui::SameLine(), ImGui::TextColored(tc[TTJ_MISS], "broken %d  dropped %d", (int)r.stick_broken, (int)r.stick_dropped);
    }
    if (r.dpad_ignored) ImGui::TextDisabled("%d D-pad press%s inside the %.0f ms padding (one press sending several directions): not counted", (int)r.dpad_ignored, r.dpad_ignored == 1 ? "" : "es",
                                            (double)S.stick.dpad_merge_ms);
    if (ImGui::BeginTable("##lanes", 7, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg)) {
        const char *hd[7] = { "lane", "notes", "EXC", "GREAT", "GOOD", "MISS", "mean ms" };
        for (const char *h : hd) ImGui::TableSetupColumn(h);
        ImGui::TableHeadersRow();
        for (int l = 0; l < TTL_COUNT; l++) {
            if (!r.lane[l].notes) continue;
            ImGui::TableNextRow();
            ImGui::TableNextColumn(), ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kLaneCol[l]), "%s", rh_lane_name(l));
            ImGui::TableNextColumn(), ImGui::Text("%d", (int)r.lane[l].notes);
            for (int k = TTJ_EXCELLENT; k <= TTJ_MISS; k++) ImGui::TableNextColumn(), ImGui::Text("%d", (int)r.lane[l].counts[k]);
            ImGui::TableNextColumn();
            if (r.lane[l].hit) ImGui::Text("%+.1f", r.lane[l].mean_ms);
            else ImGui::TextDisabled("-");
        }
        ImGui::EndTable();
    }
    ImGui::Separator();
    if (!S.lv_ended && ImGui::Button("Resume")) lv_resume();
    if (!S.lv_ended) ImGui::SameLine();
    if (ImGui::Button("Restart")) lv_start(S.lv_from);
    ImGui::SameLine();
    if (ImGui::Button("Back to the takes")) lv_back();
    ImGui::End();
}

void lv_screen()
{
    lv_toolbar();
    ImGui::TextColored(S.msg_err ? ImVec4(1.0F, 0.4F, 0.35F, 1.0F) : ImVec4(0.65F, 0.7F, 0.82F, 1.0F), "%s", S.msg.c_str());
    const ImVec2 p0 = ImGui::GetCursorScreenPos(), av = ImGui::GetContentRegionAvail();
    const float s = std::max(0.5F, std::min(av.x / 320.0F, av.y / 180.0F));
    const ImVec2 o(p0.x + (av.x - 320.0F * s) * 0.5F, p0.y);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const bool fight_shown = S.fight_on && !S.fight_wait;   // the fight's match is the picture (the window clear there: rhstudio_frame)
    if (S.fight_on) {
        S.pv_rect[0] = o.x, S.pv_rect[1] = o.y, S.pv_rect[2] = fight_shown ? 320.0F * s : 0.0F, S.pv_rect[3] = 180.0F * s;
        const ImGuiIO &io = ImGui::GetIO();
        const float sx = io.DisplayFramebufferScale.x, sy = io.DisplayFramebufferScale.y, fbh = io.DisplaySize.y * sy;
        if (S.env.match.set_rect) {
            if (fight_shown) S.env.match.set_rect(S.env.match.user, (s32)(o.x * sx), (s32)(fbh - (o.y + 180.0F * s) * sy), (s32)(320.0F * s * sx), (s32)(180.0F * s * sy));
            else S.env.match.set_rect(S.env.match.user, 0, 0, 1, 1);   // (loading: out of sight)
        }
    }
    if (fight_shown)   // the highway's band darkened over the match, so the notes read
        dl->AddRectFilled(ImVec2(o.x, o.y + 128.0F * s), ImVec2(o.x + 320.0F * s, o.y + 180.0F * s), IM_COL32(6, 8, 18, 150));
    else {   // the stage: a plain night sky and a floor (the fight off: the match's own picture isn't run here)
        dl->AddRectFilledMultiColor(o, ImVec2(o.x + 320.0F * s, o.y + 110.0F * s), IM_COL32(18, 22, 52, 255), IM_COL32(18, 22, 52, 255),
                                    IM_COL32(60, 44, 92, 255), IM_COL32(60, 44, 92, 255));
        dl->AddRectFilled(ImVec2(o.x + 70.0F * s, o.y + 84.0F * s), ImVec2(o.x + 250.0F * s, o.y + 90.0F * s), IM_COL32(120, 130, 170, 255));
        dl->AddRectFilledMultiColor(ImVec2(o.x + 80.0F * s, o.y + 90.0F * s), ImVec2(o.x + 240.0F * s, o.y + 104.0F * s), IM_COL32(70, 76, 110, 255),
                                    IM_COL32(70, 76, 110, 255), IM_COL32(30, 30, 50, 255), IM_COL32(30, 30, 50, 255));
        dl->AddRectFilled(ImVec2(o.x, o.y + 110.0F * s), ImVec2(o.x + 320.0F * s, o.y + 180.0F * s), IM_COL32(6, 8, 18, 255));
    }
    // the HUD: the rhythm mode's highway with the beat map's lines, the counts
    static UiDrawList hud;
    hud.count = 0;
    const double ms = S.playing ? pos_now() : S.pause_ms;
    const double tick = ms * 0.06;
    f64 gt[160];
    u8 gb[160];
    TtGrid grid = { gt, gb, 0, nullptr, -1 };
    const RhChart *c = S.lv_chart;
    if (c) {
        f64 ahead;
        const f64 behind = timingtest_highway_span(&ahead);
        grid.n = rh_beat_lines(c, tick - behind, tick + ahead, gt, gb, 160);
    }
    const TtJudge *j = &S.lv_play->judge;
    grid.holds = S.lv_play->hold, grid.last_rel = S.lv_play->last_rel;
    timingtest_draw_highway_grid(j, (s32)floor(tick), &hud, &grid);
    char buf[160];
    snprintf(buf, sizeof buf, "%s   %.2fx", c && c->title[0] ? c->title : "PREVIEW", (double)S.speed);
    uidl_text(&hud, 4.0F, 4.0F, 4.6F, ui_rgba(150, 230, 255, 255), buf);
    if (ms < 0.0) {   // the lead-in: a countdown to the song's start while the first notes scroll in (the rhythm mode's)
        snprintf(buf, sizeof buf, "GET READY   %d", (int)ceil(-ms / 1000.0));
        uidl_text(&hud, 160.0F - uidl_text_w(buf, 5.0F) * 0.5F, 20.0F, 5.0F, ui_rgba(255, 224, 90, 255), buf);
    }
    snprintf(buf, sizeof buf, "%s %d   %s %d   %s %d   %s %d", timingtest_judgment_name(TTJ_EXCELLENT), (int)j->counts[TTJ_EXCELLENT],
             timingtest_judgment_name(TTJ_GREAT), (int)j->counts[TTJ_GREAT], timingtest_judgment_name(TTJ_GOOD), (int)j->counts[TTJ_GOOD],
             timingtest_judgment_name(TTJ_MISS), (int)j->counts[TTJ_MISS]);
    uidl_text(&hud, 316.0F - uidl_text_w(buf, 3.8F), 4.0F, 3.8F, ui_rgba(230, 232, 245, 255), buf);
    if (S.lv_play->nhold) {   // the holds: let go in time, held past the end, broken, dropped
        RhReport rr;
        rh_play_report(S.lv_play, &rr);
        float y = 10.0F;
        if (rr.holds) {
            snprintf(buf, sizeof buf, "HOLDS %d  LET GO %d  HELD %d  BROKEN %d  DROP %d", (int)rr.holds, (int)rr.rel_hit, (int)rr.rel_auto, (int)rr.broken,
                     (int)rr.dropped);
            uidl_text(&hud, 316.0F - uidl_text_w(buf, 3.2F), y, 3.2F, ui_rgba(200, 205, 225, 255), buf);
            y += 4.6F;
        }
        if (rr.stick_holds) {
            snprintf(buf, sizeof buf, "STICK HOLDS %d  KEPT %d  BROKEN %d  DROP %d", (int)rr.stick_holds, (int)rr.stick_kept, (int)rr.stick_broken, (int)rr.stick_dropped);
            uidl_text(&hud, 316.0F - uidl_text_w(buf, 3.2F), y, 3.2F, ui_rgba(200, 205, 225, 255), buf);
        }
    }
    if (S.fight_on) {   // the fight: its counts, small, under the title (the merged notes, the targets landed and missed so far)
        RfStats fs;
        if (S.fight_wait) {
            snprintf(buf, sizeof buf, "FIGHT: LOADING %s VS %s", fight_label(S.fight_running[0]).c_str(), fight_label(S.fight_running[1]).c_str());
            uidl_text(&hud, 4.0F, 16.0F, 3.0F, ui_rgba(190, 200, 225, 230), buf);
        } else if (S.env.match.fight_stats && S.env.match.fight_stats(S.env.match.user, &fs)) {   // (two lines: a UI text is 47 characters at most)
            snprintf(buf, sizeof buf, "FIGHT  TARGETS %u  MERGED %u  GAP %dF", (unsigned)fs.targets, (unsigned)fs.merged, (int)fs.merge_gap);
            uidl_text(&hud, 4.0F, 16.0F, 3.0F, ui_rgba(190, 200, 225, 230), buf);
            snprintf(buf, sizeof buf, "LANDED %u  MISSED %u", (unsigned)fs.landed, (unsigned)fs.targets_missed);
            uidl_text(&hud, 4.0F, 20.0F, 3.0F, ui_rgba(190, 200, 225, 230), buf);
        }
    }
    if (S.last_hit_lane >= 0 && SDL_GetTicksNS() - S.last_hit_ns < 250000000ull) {   // which pad hit last
        snprintf(buf, sizeof buf, "%s  %s", rh_lane_name(S.last_hit_lane), S.last_hit_tag.c_str());
        uidl_text(&hud, 4.0F, 11.0F, 3.6F, ui_rgba(200, 205, 225, 255), buf);
    }
    dl->PushClipRect(o, ImVec2(o.x + 320.0F * s, o.y + 180.0F * s), true);
    uidl_imgui(&hud, dl, o, s);
    dl->PopClipRect();
    ImGui::Dummy(ImVec2(av.x, 180.0F * s));
    if (S.lv_report) lv_report_panel(ImVec2(o.x + 160.0F * s, o.y + 70.0F * s), s);
}

void takes_screen()
{
    if (!S.pcm) {
        ImGui::TextDisabled("%s", S.cur < 0 ? "pick a song" : "this song couldn't be decoded");
        return;
    }
    if (S.lv_on) return lv_screen();
    takes_controls();
    wave_controls();
    ImGui::SameLine(0, 18);
    ImGui::TextColored(S.msg_err ? ImVec4(1.0F, 0.4F, 0.35F, 1.0F) : S.rec ? ImVec4(1.0F, 0.55F, 0.5F, 1.0F) : ImVec4(0.65F, 0.7F, 0.82F, 1.0F), "%s", S.msg.c_str());
    ImGui::TextDisabled("R record  Space play/stop  click / shift / cmd-click / drag a box: select  Enter: into the chart  Del delete  arrows nudge 1 ms (shift 10)  G snap  "
                        "double-click a chart lane: add  right-click: delete  wheel zoom (over the labels: scroll)");
    ImGui::TextDisabled("ctrl/cmd + C copy  X cut  V paste (click where the first note goes)  D duplicate  "
                        "shift + wheel over the takes: scroll them  a take's arrow: collapse it  paused: drag the ruler / waveform to scrub  , . step");
    ImGui::TextDisabled("NOTES row: drag to add a section note  N: one at the playhead / over the selected notes  click: seek  drag: move (edges: resize)  "
                        "double-click / E: edit  P: play it  Del: delete  right-click: menu");
    ImGui::TextDisabled("CONTESTS row: drag to add a contest area (finalized at its end, its blow %.2f s later)  drag: move (edges: resize)  "
                        "drag F: the finalize point  drag B: the blow  click: seek  right-click: KO, the blow at the minimum gap, delete", RH_CONTEST_GAP_MS / 1000.0);
    if (S.sec_play_end >= 0.0) {   // a section note's span playing: at its end, paused back at its start
        if (!S.playing || S.rec) S.sec_play_end = -1.0;
        else if (pos_now() >= S.sec_play_end) pause_at(S.sec_play_a), S.sec_play_end = -1.0;
    }
    const ImVec2 p0 = ImGui::GetCursorScreenPos(), av = ImGui::GetContentRegionAvail();
    const float ov_h = 40.0F, gap = 6.0F;
    takes_view(p0, ImVec2(av.x, av.y - ov_h - gap));
    overview(ImVec2(p0.x, p0.y + av.y - ov_h), ImVec2(av.x, ov_h));
    sec_editor();
}

// --- the window ------------------------------------------------------------------------------------------------------

void song_picker()
{
    std::string label = S.cur >= 0 ? S.songs[S.cur].title + (S.songs[S.cur].artist.empty() ? "" : "  -  " + S.songs[S.cur].artist) : "pick a song";
    ImGui::SetNextItemWidth(std::min(560.0F, ImGui::GetContentRegionAvail().x * 0.45F));
    if (ImGui::BeginCombo("##song", label.c_str(), ImGuiComboFlags_HeightLargest)) {
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::InputTextWithHint("##filter", "filter", S.filter, sizeof S.filter);
        for (int i = 0; i < (int)S.songs.size(); i++) {
            const SongItem &s = S.songs[i];
            std::string row = (s.chart ? "* " : "  ") + s.title + (s.artist.empty() ? "" : "  -  " + s.artist) + "   (" + s.origin + ")";
            if (S.filter[0] && lower(row).find(lower(S.filter)) == std::string::npos) continue;
            ImGui::PushID(i);
            if (ImGui::Selectable(row.c_str(), i == S.cur) && i != S.cur) {
                if (S.dirty || S.secs_dirty) S.want = i;
                else load_song(i);
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("the songs the themes use (* : has a chart)");
}

// The quit the player held for the prompt, let through (SDL_AppEvent asks rhstudio_hold_quit again: quit_ok says yes).
void quit_now()
{
    S.want_quit = false, S.quit_ok = true;
    SDL_Event e;
    SDL_zero(e);
    e.type = SDL_EVENT_QUIT;
    SDL_PushEvent(&e);
}

void unsaved_modal()
{
    if ((S.want >= 0 || S.want_quit) && !ImGui::IsPopupOpen("Unsaved changes")) ImGui::OpenPopup("Unsaved changes");
    if (ImGui::BeginPopupModal("Unsaved changes", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("%s has unsaved taps, notes or section notes.", S.cur >= 0 ? S.songs[S.cur].title.c_str() : "");
        if (S.want_quit) ImGui::TextDisabled("Save them before closing?");
        if (ImGui::Button("Save")) {
            if (save()) {
                if (S.want_quit) quit_now();
                else load_song(S.want);
            } else S.want_quit = false;   // (the save failed: stay, its error shown)
            S.want = -1;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button(S.want_quit ? "Don't save" : "Discard")) {
            if (S.want_quit) quit_now();
            else load_song(S.want);
            S.want = -1;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            S.want = -1, S.want_quit = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

} // namespace

extern "C" void rhstudio_open(const RhStudioEnv *env)
{
    S.env = *env;
    S.user_dir = env->user_dir ? env->user_dir : ".";
    S.latency_ms = env->audio_offset_ms;   // (studio_cfg_load: rhythm/studio.toml's latency_ms instead, unless --audio-offset-ms was given)
    if (!S.chart) S.chart = (RhChart *)calloc(1, sizeof *S.chart);
    S.stick = rh_stick_load((S.user_dir + "/rhythm/stick.toml").c_str());
    studio_cfg_load();
    if (const char *e = SDL_getenv("SM_RHS_WAVE"))   // (dev: the waveform's view for this run, not saved: classic, bands, spectrogram; "bands-" etc.: no attacks)
        S.wave_view = strstr(e, "spec") ? 2 : strstr(e, "band") ? 1 : 0, S.wave_attacks = !strchr(e, '-');
    det_reset();
    if (env->record_speed > 0.0F) S.rec_speed = std::max(0.5F, std::min(1.0F, env->record_speed));
    list_songs();
    S.open = true;
    fprintf(stderr, "rhythm studio: %d songs (charts in %s/rhythm)\n", (int)S.songs.size(), S.user_dir.c_str());
    // the song: --rh-record's, $SM_RHS_SONG (a key or title fragment), else the last one, else the first
    std::string want;
    if (env->record_song) want = env->record_song;
    else if (const char *e = SDL_getenv("SM_RHS_SONG")) want = e;
    else read_text(S.user_dir + "/rhythm/.studio_song", want);
    int pick = S.songs.empty() ? -1 : 0;
    if (!want.empty())
        for (int i = 0; i < (int)S.songs.size(); i++) {
            if (S.songs[i].key == want || lower(S.songs[i].title).find(lower(want)) != std::string::npos) {
                pick = i;
                break;
            }
        }
    if (pick >= 0) load_song(pick);
    if (const char *e = SDL_getenv("SM_RHS_TAPS")) {   // (dev: taps at these song ms, as T would make them: snapped, then committed)
        for (const char *p = e; *p;) {
            char *end;
            const double t = strtod(p, &end);
            if (end == p) break;
            S.take.push_back(snap_tap(t));
            p = *end == ',' ? end + 1 : end;
        }
        std::sort(S.take.begin(), S.take.end());
        take_commit();
        if (!S.beats.empty()) S.view0 = S.beats.front() - 500.0;
    }
    if (const char *e = SDL_getenv("SM_RHS_SCREEN")) S.open_tab = !strcmp(e, "scenes") ? 1 : !strcmp(e, "takes") ? 2 : 0;   // (dev: open on that screen)
    if (env->record_song) {   // --rh-record: the takes screen, recording armed
        S.open_tab = 2;
        char m[200];
        snprintf(m, sizeof m, "record armed at %.2fx: Start on the pad, R or Record begins (the song from the playhead), and stops", (double)S.rec_speed);
        say(m);
    }
    // (dev: takes made offline from pad scripts, "SPEED@SCRIPT|SPEED@SCRIPT", each script "frame:BTNS[:sx:sy:cx:cy];..." in the player's
    // frames (60 a second) from the song's start: dev_take)
    if (const char *e = SDL_getenv("SM_RHS_REC_SCRIPT")) {
        std::string all = e;
        for (size_t a = 0; a < all.size();) {
            size_t b = all.find('|', a);
            if (b == std::string::npos) b = all.size();
            const std::string one = all.substr(a, b - a);
            const size_t at = one.find('@');
            if (at != std::string::npos) dev_take((float)atof(one.substr(0, at).c_str()), one.substr(at + 1).c_str());
            a = b + 1;
        }
    }
    if (const char *e = SDL_getenv("SM_RHS_HOLD_MIN")) S.hold_min = (float)atof(e);   // (dev: the hold threshold for this run, not saved)
    if (const char *e = SDL_getenv("SM_RHS_LEAD")) S.lead_ms = (float)std::max(0.0, std::min(RH_LEAD_MAX_MS, atof(e)));   // (dev: the lead-in for this run, not saved)
    if (const char *e = SDL_getenv("SM_RHS_COMBINE")) {   // (dev: "N,W,DIV": Propose with those)
        int n = 2, div = 0;
        float w = 40.0F;
        sscanf(e, "%d,%f,%d", &n, &w, &div);
        S.comb_n = n, S.comb_w = w, S.comb_div = div;
        propose();
    }
    if (SDL_getenv("SM_RHS_ACCEPT")) accept_proposal();          // (dev: accept the proposal)
    if (const char *e = SDL_getenv("SM_RHS_SELECT")) {          // (dev: "row,ms0,ms1": select that take row's notes in the span)
        int row;
        double a, b;
        if (sscanf(e, "%d,%lf,%lf", &row, &a, &b) == 3 && row >= 0 && row < (int)S.takes.size())
            for (s32 i = 0; i < S.takes[row].t.n; i++) S.takes[row].sel[(size_t)i] = S.takes[row].t.note[i].ms >= a && S.takes[row].t.note[i].ms <= b;
    }
    if (SDL_getenv("SM_RHS_ADD")) add_selected();                // (dev: the selected notes into the chart, as Enter)
    if (const char *e = SDL_getenv("SM_RHS_VIEW")) sscanf(e, "%lf,%lf", &S.view0, &S.span);   // (dev: "ms0,span": the view)
    // (dev: copy / paste, in this order: $SM_RHS_GRID=DIV the grid; $SM_RHS_CSEL="ms0,ms1" the chart's notes in the span selected;
    // $SM_RHS_COPY / $SM_RHS_CUT; $SM_RHS_PASTE=MS a paste-mode click there (on the grid); $SM_RHS_PASTE_OFF="N" (beats) or "Nms" (Paste
    // at...); $SM_RHS_DUP (ctrl+D); $SM_RHS_PASTE_GHOST=MS paste mode left on, its ghost there)
    if (const char *e = SDL_getenv("SM_RHS_GRID")) S.comb_div = std::max(0, atoi(e));
    if (const char *e = SDL_getenv("SM_RHS_CSEL")) {
        double a, b;
        if (sscanf(e, "%lf,%lf", &a, &b) == 2) {
            clear_sel();
            for (ENote &n : S.cn) n.sel = n.ms >= a && n.ms <= b;
        }
    }
    if (SDL_getenv("SM_RHS_COPY")) copy_selected(false);
    if (SDL_getenv("SM_RHS_CUT")) copy_selected(true);
    if (const char *e = SDL_getenv("SM_RHS_PASTE"))
        paste_clip(std::max(0.0, rhedit::snap(atof(e), S.beats.data(), (int)S.beats.size(), S.comb_div, true)), S.clip, "pasted");
    if (const char *e = SDL_getenv("SM_RHS_PASTE_OFF")) paste_offset(atof(e), !strstr(e, "ms"));
    if (SDL_getenv("SM_RHS_DUP")) duplicate_selected();
    if (const char *e = SDL_getenv("SM_RHS_PASTE_GHOST")) S.paste_mode = !S.clip.empty(), S.dev_paste_at = atof(e);
    // (dev: the takes' collapsed group: $SM_RHS_COLLAPSE="ID,ID,..." those takes collapsed (saved, as their buttons); $SM_RHS_COLL_OPEN=0|1
    // the group shown (saved); $SM_RHS_TAKES_SCROLL=PX the takes' area scrolled)
    if (const char *e = SDL_getenv("SM_RHS_COLLAPSE"))
        for (const char *p = e; *p;) {
            char *end;
            const long id = strtol(p, &end, 10);
            if (end == p) break;
            for (int k = 0; k < (int)S.takes.size(); k++)
                if (S.takes[k].t.id == id) take_collapse(k, true);
            p = *end == ',' ? end + 1 : end;
        }
    if (const char *e = SDL_getenv("SM_RHS_COLL_OPEN")) S.coll_open = atoi(e) != 0, takes_state_save();
    if (const char *e = SDL_getenv("SM_RHS_TAKES_SCROLL")) S.rows_scroll = (float)atof(e);
    if (const char *e = SDL_getenv("SM_RHS_LV")) {   // (dev: the preview offline, "AT_MS[,report]": $SM_RHS_LV_SCRIPT's presses "MS:LANE;..." (song ms,
        // the latency off) judged as a play would, the preview shown paused at AT_MS, its report up with ",report")
        double at = 0.0;
        sscanf(e, "%lf", &at);
        S.open_tab = 2;
        if (const char *f = SDL_getenv("SM_RHS_FIGHT")) {   // (dev: "P1,P2[,GAP]": the fight on, its match stepped offline to AT_MS)
            char a[24] = "", b[24] = "";
            int gap = 0;
            if (sscanf(f, "%23[^,],%23[^,],%d", a, b, &gap) >= 2) S.fight = true, S.fight_id[0] = a, S.fight_id[1] = b, S.dev_fight_at = at;
            if (gap > 0) S.fight_gap = gap;
            if (SDL_getenv("SM_RHS_FIGHT_CLICK")) S.fight_click = true;
        }
        lv_build(rh_lead_start(0.0, (double)S.lead_ms));   // (from the song's beginning: the lead-in, as the Preview button; AT_MS may be in it)
        if (S.lv_play) {
            S.lv_on = true, S.lv_prev_speed = S.speed;
            RhFire f;
            for (const char *p = SDL_getenv("SM_RHS_LV_SCRIPT"); p && *p;) {
                const size_t len = strcspn(p, ";");
                char item[64], lane[16] = "";
                snprintf(item, sizeof item, "%.*s", (int)std::min(len, sizeof item - 1), p);
                p += len + (p[len] ? 1 : 0);
                double ms = 0.0;
                if (sscanf(item, "%lf:%15s", &ms, lane) != 2 || ms > at) continue;
                lv_advance(ms);
                const bool up = lane[0] == '^';   // ("MS:^LANE": that lane let go)
                const s32 l = rh_lane_parse(lane + (up ? 1 : 0));
                if (l >= 0 && up) rh_play_release(S.lv_play, S.lv_chart, l, ms * 0.06, (s32)floor(ms * 0.06));
                else if (l >= 0) rh_play_press(S.lv_play, S.lv_chart, l, ms * 0.06, (s32)floor(ms * 0.06), &f), S.last_hit_lane = l;
            }
            lv_advance(at);
            S.pause_ms = at;
            if (strstr(e, "report")) S.lv_report = true, lv_report_log();
            if (S.fight) {   // (the fight's match: loaded, armed from the lead-in's start, then stepped to AT_MS: lv_frame)
                fight_roster_load();
                if (fight_ensure()) S.fight_wait = true;
                else fprintf(stderr, "rhythm studio: the fight can't run: %s\n", S.fight_err.c_str());
            }
        }
    }
    if (const char *e = SDL_getenv("SM_RHS_LV_LIVE")) {   // (dev: "FROM_MS@AT_MS": a live preview from FROM_MS once the app has run AT_MS)
        S.lv_live_from = atof(e), S.open_tab = 2;
        char a[24] = "", b[24] = "";
        int gap = 0;
        const char *f = SDL_getenv("SM_RHS_FIGHT");   // (with the fight: "P1,P2[,GAP]")
        if (f && sscanf(f, "%23[^,],%23[^,],%d", a, b, &gap) >= 2) S.fight = true, S.fight_id[0] = a, S.fight_id[1] = b, S.fight_gap = gap > 0 ? gap : S.fight_gap;
        if (const char *at = strchr(e, '@')) S.lv_live_at = atof(at + 1);
    }
    if (const char *e = SDL_getenv("SM_RHS_REC_LIVE")) {   // (dev: a live recording from a scripted pad, its frames on the wall clock; quits after)
        dev_live = (RhScript *)calloc(1, sizeof *dev_live);
        if (dev_live && rh_script_parse(dev_live, e) > 0) S.open_tab = 2;
        else free(dev_live), dev_live = nullptr;
    }
    if (const char *e = SDL_getenv("SM_RHS_SEC_ADD")) {   // (dev: "A_S,B_S,TEXT|...": section notes added, as the editor's OK; "\n" in TEXT a new line)
        for (const char *p = e; *p;) {
            const size_t len = strcspn(p, "|");
            const std::string one(p, len);
            p += len + (p[len] ? 1 : 0);
            double a = 0.0, b = 0.0;
            int at = 0;
            if (sscanf(one.c_str(), "%lf,%lf,%n", &a, &b, &at) < 2 || !at) continue;
            std::string text;
            for (size_t k = (size_t)at; k < one.size(); k++)
                if (one[k] == '\\' && k + 1 < one.size() && one[k + 1] == 'n') text += '\n', k++;
                else text += one[k];
            std::vector<Sect> nv = S.secs;
            nv.push_back(Sect{ a * 1000.0, b * 1000.0, text });
            secs_set(nv, "section note added", (int)nv.size() - 1);
        }
    }
    if (const char *e = SDL_getenv("SM_RHS_SEC_SEL")) S.sec_sel = atoi(e) >= 1 && atoi(e) <= (int)S.secs.size() ? atoi(e) - 1 : -1;   // (dev: that note selected, 1-based)
    if (const char *e = SDL_getenv("SM_RHS_SEC_EDIT")) {   // (dev: the editor open on note N (1-based), or "new" (at the playhead))
        const int k = atoi(e) - 1;
        if (!strcmp(e, "new")) sec_new();
        else if (k >= 0 && k < (int)S.secs.size()) sec_edit_begin(k, S.secs[k].a, S.secs[k].b, S.secs[k].text);
    }
    if (const char *e = SDL_getenv("SM_RHS_CAL")) {   // (dev: "OFF,JIT[,N]": the calibration panel open after N taps (default 24) at OFF +- JIT ms, as a run that finished)
        double off = 0.0, jit = 0.0;
        int n = 24;
        if (sscanf(e, "%lf,%lf,%d", &off, &jit, &n) >= 2) {
            S.cal.open = true, S.cal.want = std::max(8, std::min(64, n));
            const double beat = 60000.0 / S.cal.bpm;
            rh_calib_init(&S.cal.c, kCalFirstMs, beat, kCalCountIn, S.cal.want);
            u32 rng = 4242u;
            for (int k = 0; k < n; k++) {
                rng = rng * 1664525u + 1013904223u;
                const double j = jit * (2.0 * (double)(rng >> 8) / (double)(1u << 24) - 1.0);
                const double wild = k == n / 3 ? 140.0 : k == 2 * n / 3 ? -120.0 : 0.0;   // (two wild taps: the outliers drawn)
                rh_calib_tap(&S.cal.c, kCalFirstMs + beat * (kCalCountIn + k) + off + j + wild, nullptr, nullptr);
            }
            S.cal.end = "done";
            RhCalibResult r;
            if (rh_calib_result(&S.cal.c, &r)) {
                fprintf(stderr, "rhythm studio: calibration (dev) %d taps, median %+.1f, mean %+.1f, sd %.1f, MAD %.1f, outliers %d\n", r.n, r.median, r.mean, r.sd,
                        r.mad, r.outliers);
                if (SDL_getenv("SM_RHS_CAL_USE")) cal_use(r.median), S.cal.open = false;   // (dev: "Use N ms" pressed)
            }
        }
    }
    if (SDL_getenv("SM_RHS_CAL_LIVE")) cal_open(), cal_start();   // (dev: a live calibration on the real transport, tapped by script: cal_frame)
    if (const char *e = SDL_getenv("SM_RHS_SHIFT")) {   // (dev: "all|ID[,ID...][:LAT]": those takes re-timed to latency LAT (default the field's), as "Shift")
        const char *colon = strchr(e, ':');
        shift_open();
        S.shift_scope = !strncmp(e, "all", 3) ? 1 : 0;
        if (!S.shift_scope) {
            S.shift_ids.clear();
            for (const char *p = e; p && *p && p != colon; p = strchr(p, ',') ? strchr(p, ',') + 1 : nullptr) S.shift_ids.push_back(atoi(p));
        }
        if (colon) S.shift_lat = (float)atof(colon + 1);
        if (SDL_getenv("SM_RHS_SHIFT_OPEN")) S.open_tab = 2;   // (dev: the dialog left open, showing what it would do)
        else S.shift_req = false, shift_apply();
    }
    if (const char *e = SDL_getenv("SM_RHS_AREA")) {   // (dev: "start,end,finalize,blow[,ko]" in ms: a contest area added as the row's drag adds one)
        double v[4] = { 0, 0, 0, 0 };
        int ko = 0;
        if (sscanf(e, "%lf,%lf,%lf,%lf,%d", &v[0], &v[1], &v[2], &v[3], &ko) >= 4) {
            std::vector<RhContest> nv = S.areas;
            RhContest a{};
            a.start_ms = v[0], a.end_ms = v[1], a.finalize_ms = v[2], a.blow_ms = v[3], a.ko = ko != 0;
            nv.push_back(a);
            areas_set(nv, "contest area added", (int)nv.size() - 1);
        }
    }
    if (const char *e = SDL_getenv("SM_RHS_UNDO")) for (int k = atoi(e); k > 0; k--) notes_undo(true);   // (dev: ctrl+Z that many times, after the edits above)
    if (SDL_getenv("SM_RHS_SAVE")) save();   // (dev: save at once, as ctrl+S; after the dev edits)
    if (const char *e = SDL_getenv("SM_RHS_AT")) S.pause_ms = atof(e) * 1000.0;   // (dev: the paused playhead at that second)
    if (const char *e = SDL_getenv("SM_RHS_PLAY")) play_from(atof(e) * 1000.0);   // (dev: start playing at that second)
    if (const char *e = SDL_getenv("SM_RHS_SCRUB"))   // (dev: "MS,MS,...": the paused playhead scrubbed there, one place a frame, as a drag: a grain each)
        for (const char *p = e; *p;) {
            char *end;
            const double t = strtod(p, &end);
            if (end == p) break;
            dev_scrub.push_back(t);
            p = *end == ',' ? end + 1 : end;
        }
}

extern "C" void rhstudio_close(void)
{
    if (!S.open) return;
    fight_stop();
    cal_stop("closed"), S.cal.open = false;
    stop_audio();
    SJ.stop();
    if (S.secs_dirty) secs_save();   // (the section notes are the charter's own: kept on quitting, as the takes are)
    S.open = false;
}

extern "C" bool rhstudio_is_open(void) { return S.open; }
extern "C" bool rhstudio_hold_quit(void)
{
    if (!S.open || S.quit_ok || !(S.dirty || S.secs_dirty)) return false;
    S.want_quit = true;   // (unsaved_modal asks: Save / Don't save / Cancel)
    return true;
}
extern "C" bool rhstudio_busy(void)
{
    return S.open && ((S.fight_on && S.fight_wait) ||
                      (S.wave_view == 2 && SJ.started && !SJ.ready) || !dev_scrub.empty() || dev_scrub_tail > 0);   // (a capture waits for the spectrogram, a dev scrub)
}

extern "C" bool rhstudio_event(const SDL_Event *ev)
{
    if (!S.open || ev->type != SDL_EVENT_KEY_DOWN || ImGui::GetIO().WantTextInput) return false;
    const bool cmd = (ev->key.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0, shift = (ev->key.mod & SDL_KMOD_SHIFT) != 0;
    if (S.cal.open) {   // the calibration's keys: Space taps (at the key event's own time) or starts it, Esc closes it; the studio's keys wait
        if (ev->key.scancode == SDL_SCANCODE_SPACE && !ev->key.repeat) {
            if (S.cal.running) cal_tap(ev->key.timestamp);
            else cal_start();
        } else if (ev->key.scancode == SDL_SCANCODE_ESCAPE)
            cal_stop("closed"), S.cal.open = false;
        return true;
    }
    if (S.screen == 2 && S.lv_on) {   // the preview's keys
        switch (ev->key.scancode) {
        case SDL_SCANCODE_SPACE:
            if (!ev->key.repeat) lv_toggle();
            return true;
        case SDL_SCANCODE_ESCAPE: lv_back(); return true;
        default: return true;   // (the takes' keys wait: the chart is untouched while it plays)
        }
    }
    if (S.screen == 2 && S.sec_edit != -1) return false;   // (the section note editor's: ImGui's)
    if (S.screen == 2) {   // the takes screen's keys
        const bool secsel = S.sec_sel >= 0 && S.sec_sel < (int)S.secs.size();
        switch (ev->key.scancode) {
        case SDL_SCANCODE_N:   // a section note: over the selected notes' span, else at the playhead
            if (cmd || ev->key.repeat) return !cmd;
            sec_new();
            return true;
        case SDL_SCANCODE_E:   // the selected section note's text
            if (cmd || !secsel) return false;
            sec_edit_begin(S.sec_sel, S.secs[S.sec_sel].a, S.secs[S.sec_sel].b, S.secs[S.sec_sel].text);
            return true;
        case SDL_SCANCODE_P:   // the selected section note's span played
            if (cmd || !secsel || ev->key.repeat) return !cmd && secsel;
            sec_play(S.sec_sel);
            return true;
        case SDL_SCANCODE_SPACE:
            if (ev->key.repeat) return true;
            if (S.rec) pause_at(pos_now());
            else toggle_play();
            return true;
        case SDL_SCANCODE_R:
            if (cmd || ev->key.repeat) return cmd ? false : true;
            if (S.rec) pause_at(pos_now());
            else rec_start();
            return true;
        case SDL_SCANCODE_RETURN:
        case SDL_SCANCODE_KP_ENTER:
            if (S.paste_mode) paste_clip(S.paste_at, S.clip, "pasted");
            else add_selected();
            return true;
        case SDL_SCANCODE_C:   // copy / cut / paste / duplicate (ctrl or cmd)
        case SDL_SCANCODE_X:
        case SDL_SCANCODE_V:
        case SDL_SCANCODE_D:
            if (!cmd) return false;
            if (ev->key.repeat) return true;
            if (ev->key.scancode == SDL_SCANCODE_V) paste_key();
            else if (ev->key.scancode == SDL_SCANCODE_D) duplicate_selected();
            else copy_selected(ev->key.scancode == SDL_SCANCODE_X);
            return true;
        case SDL_SCANCODE_DELETE:
        case SDL_SCANCODE_BACKSPACE:
            if (secsel) sec_delete(S.sec_sel), S.sec_sel = -1;
            else delete_selected();
            return true;
        case SDL_SCANCODE_LEFT: move_selected(shift ? -10.0 : -1.0, "selected notes nudged"); return true;
        case SDL_SCANCODE_RIGHT: move_selected(shift ? 10.0 : 1.0, "selected notes nudged"); return true;
        case SDL_SCANCODE_G: snap_selected(); return true;
        case SDL_SCANCODE_COMMA:   // the paused playhead a scrub step back / on, its grain playing (shift: 1 ms)
        case SDL_SCANCODE_PERIOD:
            if (cmd) return false;
            scrub_nudge(ev->key.scancode == SDL_SCANCODE_COMMA ? -1 : 1, shift);
            return true;
        case SDL_SCANCODE_H:
            if (cmd || ev->key.repeat) return !cmd;
            toggle_hold_selected();
            return true;
        case SDL_SCANCODE_ESCAPE:
            if (S.paste_mode) S.paste_mode = false, say("paste cancelled");
            else clear_sel(), S.sec_sel = -1;
            return true;
        case SDL_SCANCODE_HOME:
            if (!S.rec) seek(0.0), S.view0 = -200.0;
            return true;
        case SDL_SCANCODE_S:
            if (!cmd) return false;
            save();
            return true;
        case SDL_SCANCODE_Z:
            if (!cmd) return false;
            notes_undo(!shift);
            return true;
        case SDL_SCANCODE_Y:
            if (!cmd) return false;
            notes_undo(false);
            return true;
        default: return false;
        }
    }
    switch (ev->key.scancode) {
    case SDL_SCANCODE_T:
    case SDL_SCANCODE_J:
        if (!ev->key.repeat && S.playing) {   // the press's own time on the song's heard clock, less the output's latency
            const double t = snap_tap(rh_take_song_ms(pos_at(ev->key.timestamp), S.latency_ms, S.speed));
            S.take.insert(std::upper_bound(S.take.begin(), S.take.end(), t), t);
        }
        return true;
    case SDL_SCANCODE_SPACE:
        if (!ev->key.repeat) toggle_play();
        return true;
    case SDL_SCANCODE_HOME: seek(0.0), S.view0 = -200.0; return true;
    case SDL_SCANCODE_LEFT: nudge_sel(shift ? -10.0 : -1.0); return true;
    case SDL_SCANCODE_RIGHT: nudge_sel(shift ? 10.0 : 1.0); return true;
    case SDL_SCANCODE_COMMA:   // the paused playhead a scrub step back / on, its grain playing (shift: 1 ms)
    case SDL_SCANCODE_PERIOD:
        if (cmd) return false;
        scrub_nudge(ev->key.scancode == SDL_SCANCODE_COMMA ? -1 : 1, shift);
        return true;
    case SDL_SCANCODE_S:
        if (!cmd) return false;
        save();
        return true;
    case SDL_SCANCODE_Z:
        if (!cmd) return false;
        undo_redo(!shift);
        return true;
    case SDL_SCANCODE_Y:
        if (!cmd) return false;
        undo_redo(false);
        return true;
    case SDL_SCANCODE_DELETE:
    case SDL_SCANCODE_BACKSPACE: delete_sel(); return true;
    default: return false;
    }
}

extern "C" void rhstudio_frame(void)
{
    if (!S.open) return;
    clock_frame();
    cal_frame();
    pad_frame();
    lv_frame();
    spec_poll();
    if (!dev_scrub.empty() && !S.playing && ImGui::GetFrameCount() >= 8) {   // ($SM_RHS_SCRUB: the next place, once the capture renders sound)
        scrub_to(dev_scrub.front(), 0.0);
        fprintf(stderr, "rhythm studio: scrub %.1f ms (grain frame %d)\n", S.pause_ms, S.grain_frame);
        dev_scrub.erase(dev_scrub.begin());
        dev_scrub_tail = 6;   // (a capture runs on until the last grain has played)
    } else if (dev_scrub.empty() && dev_scrub_tail > 0)
        dev_scrub_tail--;
    if (S.cur >= 0 && SDL_GetTicks() / 1000.0 >= S.next_poll) {   // the chart file edited elsewhere: read again when nothing here is unsaved
        S.next_poll = SDL_GetTicks() / 1000.0 + 0.5;
        const time_t mt = file_mtime(S.chart_path);
        if (mt && mt != S.chart_mtime) {
            if (!S.dirty) read_chart(), beats_changed(), S.songs[S.cur].chart = true, say("the chart changed on disk: read again");
            else S.chart_mtime = mt, say("the chart changed on disk; unsaved taps here (Save overwrites it)", true);
        }
    }
    const ImGuiIO &io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::Begin("Rhythm studio", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                               ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground);
    {   // the window's background, clear where the preview's match is drawn (last frame's rect)
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const ImU32 bg = ImGui::GetColorU32(ImGuiCol_WindowBg);
        const float W = io.DisplaySize.x, H = io.DisplaySize.y, *r = S.pv_rect;
        if (S.screen == 2 && S.lv_on && S.fight_on && r[2] > 0) {
            dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, r[1]), bg);
            dl->AddRectFilled(ImVec2(0, r[1] + r[3]), ImVec2(W, H), bg);
            dl->AddRectFilled(ImVec2(0, r[1]), ImVec2(r[0], r[1] + r[3]), bg);
            dl->AddRectFilled(ImVec2(r[0] + r[2], r[1]), ImVec2(W, r[1] + r[3]), bg);
        } else
            dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, H), bg);
    }
    ImGui::TextUnformatted("RHYTHM STUDIO");
    ImGui::SameLine(0, 16);
    song_picker();
    ImGui::SameLine();
    ImGui::BeginDisabled(S.cur < 0);
    if (ImGui::Button(S.dirty || S.secs_dirty ? "Save *" : "Save")) save();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled("%s", S.cur >= 0 ? S.chart_path.c_str() : "");
    if (ImGui::BeginTabBar("##screens")) {
        if (ImGui::BeginTabItem("Beats", nullptr, S.open_tab == 0 ? ImGuiTabItemFlags_SetSelected : 0)) {
            if (S.screen == 2 && S.rec) pause_at(pos_now());
            S.screen = 0;
            if (S.env.match.set_rect) S.env.match.set_rect(S.env.match.user, 0, 0, 1, 1);   // (the preview's match out of sight)
            beat_screen();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Takes", nullptr, S.open_tab == 2 ? ImGuiTabItemFlags_SetSelected : 0)) {
            S.screen = 2;
            if (S.env.match.set_rect) S.env.match.set_rect(S.env.match.user, 0, 0, 1, 1);   // (the preview's match out of sight)
            takes_screen();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
        S.open_tab = -1;
    }
    unsaved_modal();
    ImGui::End();
    cal_window();
}

#else // !SM_IMGUI

extern "C" void rhstudio_open(const RhStudioEnv *) {}
extern "C" void rhstudio_close(void) {}
extern "C" bool rhstudio_is_open(void) { return false; }
extern "C" bool rhstudio_hold_quit(void) { return false; }
extern "C" bool rhstudio_busy(void) { return false; }
extern "C" void rhstudio_frame(void) {}
extern "C" bool rhstudio_event(const SDL_Event *) { return false; }

#endif
