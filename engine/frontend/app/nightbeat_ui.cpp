// nightbeat_ui.cpp — the beat editor of the night victory screen (nightbeat.h), a panel of the victory studio's Night tab. The same
// ideas as the rhythm studio's beat screen (rhstudio.cpp: a waveform with the song's attacks along its foot, beats as lines, a ruler that
// seeks, wheel zoom, drag a beat, right-click deletes, undo), on the night songs: the beats here carry a CUE flag (the ones a change on the
// victory screen may land on). Playback goes through the app's rhythm-song voice (audio.h), the user's to start.
extern "C" {
#include "au_clip.h"
#include "audio.h"
#include "nightbeat.h"
#include "nightpool.h"
#include "rhythm_beats.h"
}

#ifdef SM_IMGUI
#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <string>
#include <vector>

#include "imgui.h"

namespace {

struct Snap {
    std::vector<double> ms;
    std::vector<unsigned char> cue;
};

struct Ed {
    bool init = false;
    std::string ref;              // the song on show ("" none)
    s16 *pcm = nullptr;
    u32 frames = 0, ch = 0, rate = 0;
    double song_ms = 0.0;
    std::vector<float> lo, hi;    // a millisecond each
    float peak = 1.0F;
    RhOnsets ons = {};
    NbSong *song = nullptr;       // the beats being edited
    bool dirty = false, detected = false;   // (detected: not from a sidecar, unsaved)
    std::vector<Snap> undo, redo;
    int sel = -1, drag = -1;
    Snap drag_from;
    bool dragged = false;
    double view0 = -200.0, span = 12000.0;
    bool playing = false;
    double pause_ms = 0.0, clk_ms = 0.0;
    int per_bar = 4, phase = 0;
    std::string msg;
    bool msg_err = false;
    bool auto_done = false;
} E;

void say(const std::string &m, bool err = false) { E.msg = m, E.msg_err = err; }

// The file of a reference: a jingles/ name in the night pool's folder, a library song ("song:bump_0053") the song library's (nightpool.h).
bool path_of(const std::string &ref, char *out, size_t n)
{
    return nightpool_jingle_path(ref.c_str(), out, n);   // (a jingles/ file, or a library song's file)
}

Snap snap_of() { return Snap{ std::vector<double>(E.song->ms, E.song->ms + E.song->n), std::vector<unsigned char>(E.song->cue, E.song->cue + E.song->n) }; }

void apply(const Snap &s)
{
    E.song->n = (s32)s.ms.size();
    for (s32 i = 0; i < E.song->n; i++) E.song->ms[i] = s.ms[(size_t)i], E.song->cue[i] = s.cue[(size_t)i];
    nightbeat_recount(E.song);
}

void edit(const Snap &before, const char *what)
{
    E.undo.push_back(before);
    if (E.undo.size() > 300) E.undo.erase(E.undo.begin());
    E.redo.clear();
    E.dirty = true;
    nightbeat_recount(E.song);
    say(what);
}

void undo_redo(bool is_undo)
{
    std::vector<Snap> &from = is_undo ? E.undo : E.redo, &to = is_undo ? E.redo : E.undo;
    if (from.empty() || !E.song) return;
    to.push_back(snap_of());
    apply(from.back());
    from.pop_back();
    E.dirty = true, E.sel = -1;
    say(is_undo ? "undo" : "redo");
}

void stop_audio(struct AppAudio *au)
{
    if (au) app_audio_rhythm_song(au, nullptr, 0, 0, 0, 0.0, 1.0F);
    E.playing = false;
}

void unload(struct AppAudio *au)
{
    stop_audio(au);
    free(E.pcm);
    E.pcm = nullptr, E.frames = 0;
    rh_onsets_free(&E.ons);
    E.lo.clear(), E.hi.clear();
    free(E.song);
    E.song = nullptr;
    E.undo.clear(), E.redo.clear();
    E.sel = E.drag = -1, E.dirty = E.detected = false;
    E.ref.clear();
}

void analyse()
{
    E.song_ms = E.rate ? E.frames * 1000.0 / E.rate : 0.0;
    // a bin a millisecond of the sample's own time (an integer rate / 1000 frames a bin would draw a 44.1 kHz song 0.23 % late)
    const size_t n = E.rate ? (size_t)((u64)E.frames * 1000u / E.rate) + 1 : 1;
    E.lo.assign(n, 0.0F), E.hi.assign(n, 0.0F);
    for (u32 i = 0; i < E.frames; i++) {
        float m = 0.0F;
        for (u32 c = 0; c < E.ch; c++) m += E.pcm[(size_t)i * E.ch + c];
        m /= 32768.0F * (float)E.ch;
        const size_t k = E.rate ? (size_t)((u64)i * 1000u / E.rate) : 0;
        E.lo[k] = std::min(E.lo[k], m), E.hi[k] = std::max(E.hi[k], m);
    }
    E.peak = 1e-3F;
    for (size_t k = 0; k < n; k++) E.peak = std::max(E.peak, std::max(E.hi[k], -E.lo[k]));
    rh_onsets_free(&E.ons);
    rh_onsets(E.pcm, E.frames, E.ch, E.rate, &E.ons);
}

void detect(bool say_it)
{
    if (!E.pcm || !E.song) return;
    const Snap before = snap_of();
    NbSong *d = (NbSong *)calloc(1, sizeof *d);
    if (!d) return;
    snprintf(d->ref, sizeof d->ref, "%s", E.ref.c_str());
    if (nightbeat_detect(E.pcm, E.frames, E.ch, E.rate, d)) {
        const bool had = E.song->n > 0;
        memcpy(E.song, d, sizeof *d);
        E.detected = true, E.dirty = true, E.sel = -1;
        if (had) E.undo.push_back(before), E.redo.clear();
        if (say_it) {
            char b[120];
            snprintf(b, sizeof b, "detected %d beats, %.1f bpm (not saved yet)", E.song->n, E.song->bpm);
            say(b);
        }
    } else
        say("no tempo found in this song", true);
    free(d);
}

void load(struct AppAudio *au, const std::string &ref)
{
    unload(au);
    E.ref = ref;
    E.view0 = -200.0, E.span = 12000.0, E.pause_ms = 0.0;
    char path[1400];
    size_t len = 0;
    void *b = path_of(ref, path, sizeof path) ? SDL_LoadFile(path, &len) : nullptr;
    if (b) {
        E.pcm = au_clip_decode((const u8 *)b, len, &E.frames, &E.ch, &E.rate);
        SDL_free(b);
    }
    if (!E.pcm || !E.frames) {
        free(E.pcm);
        E.pcm = nullptr, E.frames = 0;
        say("can't read or decode " + ref, true);
        return;
    }
    analyse();
    E.song = (NbSong *)calloc(1, sizeof(NbSong));
    if (nightbeat_load(ref.c_str(), E.song)) {
        say("sidecar loaded");
    } else {
        snprintf(E.song->ref, sizeof E.song->ref, "%s", ref.c_str());
        E.song->length_ms = E.song_ms;
        detect(false);   // (lazily: in memory only, saved by the Save button)
        char b2[120];
        snprintf(b2, sizeof b2, E.song->n ? "no sidecar: %d beats detected, %.1f bpm (not saved)" : "no sidecar and no tempo found", E.song->n, E.song->bpm);
        say(b2, !E.song->n);
        E.undo.clear(), E.redo.clear(), E.dirty = false;
    }
    E.song->length_ms = E.song_ms;
}

bool save(struct AppAudio *au)
{
    (void)au;
    if (!E.song) return false;
    nightbeat_recount(E.song);
    E.song->length_ms = E.song_ms;
    if (!nightbeat_save(E.song)) {
        say("couldn't write the sidecar", true);
        return false;
    }
    nightbeat_invalidate(E.ref.c_str());
    nightpool_touch();
    E.dirty = E.detected = false;
    say("saved " + std::string(nightbeat_dir()) + "/...");
    return true;
}

double pos_now(struct AppAudio *au)
{
    if (!E.playing) return E.pause_ms;
    f64 h;
    if (au && app_audio_rhythm_clock(au, &h)) E.clk_ms = h * 1000.0;
    else E.playing = false, E.pause_ms = E.song_ms;
    return E.playing ? E.clk_ms : E.pause_ms;
}

void play_from(struct AppAudio *au, double ms)
{
    if (!au || !E.pcm) return;
    ms = std::max(0.0, std::min(E.song_ms, ms));
    app_audio_rhythm_song(au, E.pcm, E.frames, E.rate, E.ch, ms / 1000.0, 1.0F);
    E.playing = true, E.clk_ms = ms;
}

void toggle_play(struct AppAudio *au)
{
    if (!au) return;
    if (E.playing) {
        const double at = pos_now(au);
        stop_audio(au);
        E.pause_ms = at;
    } else
        play_from(au, E.pause_ms >= E.song_ms - 1.0 ? 0.0 : E.pause_ms);
}

void seek(struct AppAudio *au, double ms)
{
    if (E.playing) play_from(au, ms);
    else E.pause_ms = std::max(0.0, std::min(E.song_ms, ms));
}

int hit_insert(double ms)
{
    int i = 0;
    while (i < E.song->n && E.song->ms[i] < ms) i++;
    return i;
}

void add_beat(double ms, bool cue)
{
    if (E.song->n >= NB_MAX) return;
    const Snap before = snap_of();
    const int i = hit_insert(ms);
    for (int k = E.song->n; k > i; k--) E.song->ms[k] = E.song->ms[k - 1], E.song->cue[k] = E.song->cue[k - 1];
    E.song->ms[i] = ms, E.song->cue[i] = cue;
    E.song->n++;
    E.sel = i;
    edit(before, "beat added");
}

void delete_beat(int i)
{
    if (i < 0 || i >= E.song->n) return;
    const Snap before = snap_of();
    for (int k = i; k + 1 < E.song->n; k++) E.song->ms[k] = E.song->ms[k + 1], E.song->cue[k] = E.song->cue[k + 1];
    E.song->n--;
    E.sel = std::min(E.sel, E.song->n - 1);
    edit(before, "beat deleted");
}

void toggle_cue(int i)
{
    if (i < 0 || i >= E.song->n) return;
    const Snap before = snap_of();
    E.song->cue[i] ^= 1;
    edit(before, E.song->cue[i] ? "cue set" : "cue cleared");
}

double snap_ms(double ms, double win)
{
    f32 st = 0.0F;
    if (!E.ons.n) return ms;
    const double p = rh_onset_peak(&E.ons, ms, win, &st);
    return st > 0.5F ? p : ms;
}

void timeline(struct AppAudio *au, ImVec2 p0, ImVec2 sz)
{
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImGuiIO &io = ImGui::GetIO();
    const float ruler_h = 20.0F, W = sz.x, top = p0.y, bot = p0.y + sz.y;
    const float ons_h = sz.y * 0.18F, wav0 = top + ruler_h + 14.0F, wav1 = bot - ons_h - 4.0F;
    auto X = [&](double ms) { return p0.x + (float)((ms - E.view0) / E.span * W); };
    auto MS = [&](float x) { return E.view0 + (double)(x - p0.x) / W * E.span; };
    ImGui::SetCursorScreenPos(p0);
    ImGui::InvisibleButton("##nbruler", ImVec2(W, ruler_h));
    if (ImGui::IsItemActive() && (ImGui::IsItemActivated() || !E.playing)) seek(au, MS(io.MousePos.x));
    const bool ruler_hov = ImGui::IsItemHovered();
    ImGui::SetCursorScreenPos(ImVec2(p0.x, p0.y + ruler_h));
    ImGui::InvisibleButton("##nbbody", ImVec2(W, sz.y - ruler_h), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    const bool hov = ImGui::IsItemHovered();
    const double play = pos_now(au);
    if (E.playing && E.drag < 0 && (play < E.view0 || play > E.view0 + E.span * 0.8)) E.view0 = play - E.span * 0.2;
    if (hov || ruler_hov) {
        const double at = MS(io.MousePos.x);
        if (io.MouseWheel != 0.0F && !io.KeyShift) {
            E.span = std::max(300.0, std::min(E.song_ms + 2000.0, E.span * pow(0.85, io.MouseWheel)));
            E.view0 = at - (io.MousePos.x - p0.x) / W * E.span;
        }
        const float h = io.KeyShift ? io.MouseWheel : io.MouseWheelH;
        if (h != 0.0F) E.view0 -= h * E.span * 0.1;
        if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) E.view0 -= io.MouseDelta.x / W * E.span;
    }
    E.view0 = std::max(-E.span * 0.5, std::min(E.song_ms - E.span * 0.5, E.view0));
    dl->PushClipRect(p0, ImVec2(p0.x + W, bot), true);
    dl->AddRectFilled(p0, ImVec2(p0.x + W, bot), IM_COL32(12, 13, 20, 255));
    dl->AddRectFilled(p0, ImVec2(p0.x + W, top + ruler_h), IM_COL32(26, 29, 42, 255));
    {   // the ruler's seconds
        static const double kSteps[] = { 100, 250, 500, 1000, 2000, 5000, 10000, 30000, 60000 };
        double step = kSteps[0];
        for (double st : kSteps)
            if (st / E.span * W >= 70.0) { step = st; break; }
        for (double t = floor(E.view0 / step) * step; t <= E.view0 + E.span; t += step) {
            if (t < 0.0) continue;
            const float x = X(t);
            dl->AddLine(ImVec2(x, top + ruler_h - 6.0F), ImVec2(x, top + ruler_h), IM_COL32(160, 170, 200, 255));
            char b[24];
            if (step >= 1000.0) snprintf(b, sizeof b, "%d:%02d", (int)(t / 60000.0), (int)fmod(t / 1000.0, 60.0));
            else snprintf(b, sizeof b, "%.2f", t / 1000.0);
            dl->AddText(ImVec2(x + 3.0F, top + 3.0F), IM_COL32(160, 170, 200, 255), b);
        }
    }
    const float mid = (wav0 + wav1) * 0.5F, amp = (wav1 - wav0) * 0.49F / E.peak;
    for (int x = 0; x < (int)W; x++) {   // the waveform
        int i0 = (int)MS(p0.x + x), i1 = std::max(i0 + 1, (int)MS(p0.x + x + 1));
        if (i1 <= 0 || i0 >= (int)E.lo.size()) continue;
        i0 = std::max(0, i0), i1 = std::min((int)E.lo.size(), i1);
        float l = 0.0F, h = 0.0F;
        for (int i = i0; i < i1; i++) l = std::min(l, E.lo[(size_t)i]), h = std::max(h, E.hi[(size_t)i]);
        const float xx = p0.x + x + 0.5F;
        dl->AddLine(ImVec2(xx, mid - h * amp), ImVec2(xx, mid - l * amp + 1.0F), IM_COL32(95, 110, 150, 255));
    }
    if (E.ons.n) {   // the song's attacks along the foot
        const float base = bot - 2.0F;
        for (int x = 0; x < (int)W; x++) {
            int a = (int)(MS(p0.x + x) / E.ons.hop_ms), b = std::max(a + 1, (int)(MS(p0.x + x + 1) / E.ons.hop_ms));
            if (b <= 0 || a >= E.ons.n) continue;
            a = std::max(0, a), b = std::min(E.ons.n, b);
            float v = 0.0F;
            for (int i = a; i < b; i++) v = std::max(v, E.ons.env[i]);
            if (v > 0.2F) dl->AddLine(ImVec2(p0.x + x + 0.5F, base), ImVec2(p0.x + x + 0.5F, base - std::min(1.0F, v / 6.0F) * ons_h), IM_COL32(80, 200, 230, 220));
        }
    }
    int hot = -1;
    for (int k = 0; k < E.song->n; k++) {
        const float x = X(E.song->ms[k]);
        if (hov && fabsf(io.MousePos.x - x) < 5.0F && (hot < 0 || fabsf(io.MousePos.x - x) < fabsf(io.MousePos.x - X(E.song->ms[hot])))) hot = k;
    }
    for (int k = 0; k < E.song->n; k++) {   // the beats: a thin line; a cue a thick warm one with a diamond (every bar's downbeat by default)
        const float x = X(E.song->ms[k]);
        if (x < p0.x - 2.0F || x > p0.x + W + 2.0F) continue;
        const bool cue = E.song->cue[k] != 0;
        ImU32 col = cue ? IM_COL32(255, 170, 60, 255) : IM_COL32(110, 220, 140, 200);
        if (k == E.sel || k == E.drag) col = IM_COL32(90, 220, 255, 255);
        else if (k == hot) col = IM_COL32(255, 240, 170, 255);
        dl->AddLine(ImVec2(x, cue ? top + ruler_h + 2.0F : wav0), ImVec2(x, wav1), col, cue ? 2.5F : 1.2F);
        if (cue) {
            const float y = top + ruler_h + 8.0F;
            dl->AddQuadFilled(ImVec2(x, y - 5.0F), ImVec2(x + 5.0F, y), ImVec2(x, y + 5.0F), ImVec2(x - 5.0F, y), col);
        } else
            dl->AddCircleFilled(ImVec2(x, wav0), 2.5F, col);
    }
    float ghost_x = -1.0F;
    double ghost_ms = 0.0;
    if (hov && hot < 0 && E.drag < 0) {   // where a click adds a beat (snapped to the attack under it)
        const double px_ms = E.span / W * 8.0;
        ghost_ms = snap_ms(MS(io.MousePos.x), std::min(40.0, std::max(2.0, px_ms)));
        ghost_x = X(ghost_ms);
        for (float y = wav0; y < wav1; y += 9.0F) dl->AddLine(ImVec2(ghost_x, y), ImVec2(ghost_x, std::min(wav1, y + 5.0F)), IM_COL32(255, 255, 255, 150), 1.5F);
        dl->AddText(ImVec2(ghost_x + 4.0F, wav0 + 2.0F), IM_COL32(255, 255, 255, 190), "+ beat");
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }
    {   // the playhead
        const float x = X(play);
        dl->AddLine(ImVec2(x, top + ruler_h), ImVec2(x, bot), E.playing ? IM_COL32(255, 255, 255, 255) : IM_COL32(255, 255, 255, 190), 2.0F);
    }
    dl->PopClipRect();
    if (hov && hot >= 0) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        if (hot >= 0) E.drag = hot, E.sel = hot, E.drag_from = snap_of(), E.dragged = false;
        else add_beat(ghost_ms, io.KeyShift);
    }
    if (E.drag >= 0 && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 1.0F)) {
        const double lo = E.drag > 0 ? E.drag_from.ms[(size_t)E.drag - 1] + 1.0 : 0.0;
        const double hi = E.drag + 1 < E.song->n ? E.drag_from.ms[(size_t)E.drag + 1] - 1.0 : E.song_ms;
        E.song->ms[E.drag] = std::max(lo, std::min(hi, MS(io.MousePos.x)));
        E.dragged = true;
    }
    if (E.drag >= 0 && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
        if (E.dragged) edit(E.drag_from, "beat moved");
        E.drag = -1;
    }
    if (hov && hot >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) E.sel = hot, delete_beat(hot);
    if (hov && hot >= 0 && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) toggle_cue(hot);
    if (hov && hot >= 0)
        ImGui::SetTooltip("beat %d   %.3f s   %s\ndrag: move   double-click or C: cue on / off   right-click: delete", hot + 1, E.song->ms[hot] / 1000.0,
                          E.song->cue[hot] ? "CUE (a change may land here)" : "beat");
    else if (ruler_hov) ImGui::SetTooltip("click or drag: move the playhead");
}

}   // namespace

extern "C" void nightbeat_editor_panel(struct AppAudio *au)
{
    ImGui::SeparatorText("Night: beats");
    if (!E.init) {
        E.init = true;
        if (const char *e = SDL_getenv("SM_VS_BEATS")) load(au, e);   // dev: a song to open (and the panel scrolled to)
    }
    static int scrolled = SDL_getenv("SM_VS_BEATS") ? 3 : 0;
    if (scrolled > 0 && --scrolled == 0) ImGui::SetScrollHereY(0.0F);
    static NightEntry jn[NIGHT_MAX];
    const s32 njn = nightpool_list(NIGHT_JINGLE, jn, NIGHT_MAX);
    ImGui::SetNextItemWidth(320.0F);
    if (ImGui::BeginCombo("song##nbsong", E.ref.empty() ? "(pick a jingle)" : E.ref.c_str())) {
        for (s32 i = 0; i < njn; i++) {
            char tag[NIGHT_NAME_MAX + 8];
            snprintf(tag, sizeof tag, "%s%s", jn[i].name, nightbeat_has_file(jn[i].name) ? "  [beats]" : "");
            if (ImGui::Selectable(tag, E.ref == jn[i].name)) load(au, jn[i].name);
        }
        if (const SongLib *lib = nightpool_songlib()) {   // (the song library's songs, as the night filters name them: "song:<id>")
            ImGui::SeparatorText("library songs");
            for (s32 i = 0; i < lib->nsongs; i++) {
                char ref[NIGHT_NAME_MAX], tag[NIGHT_NAME_MAX * 2 + 16];
                snprintf(ref, sizeof ref, "song:%s", lib->songs[i].id);
                snprintf(tag, sizeof tag, "%s - %s%s##%s", lib->songs[i].title, lib->songs[i].artist, nightbeat_has_file(ref) ? "  [beats]" : "", ref);
                if (ImGui::Selectable(tag, E.ref == ref)) load(au, ref);
            }
        }
        ImGui::EndCombo();
    }
    if (E.ref.empty() || !E.song) {
        ImGui::TextDisabled("%s", E.msg.empty() ? "a song's beats: the screen's picture and scene cuts snap to the cue beats of the jingle that plays" : E.msg.c_str());
        return;
    }
    if (ImGui::Button(E.playing ? "pause (Space)" : "play (Space)")) toggle_play(au);
    ImGui::SameLine();
    if (ImGui::Button("auto-detect")) detect(true);
    ImGui::SameLine();
    ImGui::BeginDisabled(!E.dirty);
    if (ImGui::Button("save")) save(au);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!nightbeat_has_file(E.ref.c_str()));
    if (ImGui::Button("delete sidecar") && nightbeat_remove(E.ref.c_str())) nightbeat_invalidate(E.ref.c_str()), nightpool_touch(), say("sidecar deleted: detection again");
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(E.undo.empty());
    if (ImGui::Button("undo")) undo_redo(true);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(E.redo.empty());
    if (ImGui::Button("redo")) undo_redo(false);
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("fit")) E.span = E.song_ms + 400.0, E.view0 = -200.0;
    ImGui::SetNextItemWidth(70.0F);
    ImGui::InputInt("cue every", &E.per_bar, 0, 0);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(70.0F);
    ImGui::InputInt("from beat", &E.phase, 0, 0);
    E.per_bar = std::max(0, std::min(32, E.per_bar));
    ImGui::SameLine();
    if (ImGui::Button("set the cues")) {
        const Snap before = snap_of();
        nightbeat_cues_every(E.song, E.per_bar, E.phase);
        edit(before, "cues set");
    }
    ImGui::SameLine();
    if (ImGui::Button("clear beats")) {
        const Snap before = snap_of();
        E.song->n = 0, E.sel = -1;
        edit(before, "beats cleared");
    }
    int ncue = 0;
    for (int i = 0; i < E.song->n; i++) ncue += E.song->cue[i];
    ImGui::TextDisabled("%d beats, %d cues, %.1f bpm, %.1f s%s%s", E.song->n, ncue, E.song->bpm, E.song_ms / 1000.0, E.detected ? "  (detected, not saved)" : "",
                        E.dirty ? "  *edited*" : "");
    if (!E.msg.empty()) ImGui::TextColored(E.msg_err ? ImVec4(1, 0.4F, 0.4F, 1) : ImVec4(0.6F, 0.9F, 0.6F, 1), "%s", E.msg.c_str());
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const float w = std::max(200.0F, ImGui::GetContentRegionAvail().x);
    timeline(au, p0, ImVec2(w, 190.0F));
    ImGui::SetCursorScreenPos(ImVec2(p0.x, p0.y + 194.0F));
    ImGui::Dummy(ImVec2(w, 2.0F));
    ImGui::PushTextWrapPos(0.0F);
    ImGui::TextDisabled("click: add a beat (snapped to the attack under it; shift: as a cue)   drag: move   right-click: delete   double-click / C: cue on or off");
    ImGui::TextDisabled("wheel: zoom   shift+wheel / middle drag: scroll   ruler: seek   T: a beat at the playhead   Del: delete   Cmd+Z: undo   Space: play");
    ImGui::PopTextWrapPos();
    // keys (only while the panel's window has the focus and no text field does)
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput) {
        if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) toggle_play(au);
        if (ImGui::IsKeyPressed(ImGuiKey_T, false)) add_beat(snap_ms(pos_now(au), 40.0), false);
        if (ImGui::IsKeyPressed(ImGuiKey_C, false)) toggle_cue(E.sel);
        if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false)) delete_beat(E.sel);
        if (ImGui::GetIO().KeySuper && ImGui::IsKeyPressed(ImGuiKey_Z, false)) undo_redo(!ImGui::GetIO().KeyShift);
    }
    if (const char *e = SDL_getenv("SM_VS_BEATS_DETECT")) {   // dev: detect and save once (a headless run)
        if (!E.auto_done && E.song) {
            E.auto_done = true;
            if (atoi(e) >= 1) detect(true);
            if (atoi(e) >= 2) save(au);
        }
    }
}
#else
extern "C" void nightbeat_editor_panel(struct AppAudio *) {}
#endif
