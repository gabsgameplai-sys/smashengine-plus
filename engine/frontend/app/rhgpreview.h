// rhgpreview.h — the Rhythm Game's songs as audio: the song select's preview (a track's song from its preview point, crossfaded as the wheel
// lands on it) and the match's whole song. Decoding runs on a thread so a spin never stalls a frame (offline runs decode in place).
// Presentation only; the app's own music path (audio.h app_audio_preview).
#pragma once
#include "audio.h"
#include "rhgame.h"

typedef struct RhgPreview RhgPreview;
RhgPreview *rhgpv_create(bool offline);
void rhgpv_destroy(RhgPreview *pv, AppAudio *audio);
// Once a tick while the song select is up: `sel` the selected track (-1 none), `settled` ticks it has been selected. After a short rest on a
// track its preview is asked for; once decoded it fades in from the track's preview point and the last one fades out. A preview that reaches
// the end of its window starts over (crossfaded). A track's length becomes the file's own once decoded.
void rhgpv_update(RhgPreview *pv, AppAudio *audio, RhgTrackList *tracks, s32 sel, s32 settled);
bool rhgpv_playing(const RhgPreview *pv);
// The preview fades out (leaving the select, or something covering it) and a decode in flight is abandoned: when it finishes it is freed
// and never starts. Cheap to call again (nothing is asked of the audio when nothing plays). The next rhgpv_update starts it again.
void rhgpv_stop(RhgPreview *pv, AppAudio *audio);
// Something to stop: a preview asked for, playing, or decoding.
bool rhgpv_busy(const RhgPreview *pv);
// The whole song of a track, decoded now (a match's start): normalised as the themes' songs are. The caller frees pcm with free(). false: unreadable.
bool rhgpv_load_song(const RhgTrack *t, s16 **pcm, u32 *frames, u32 *rate, u32 *channels);
