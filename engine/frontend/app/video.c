// video.c — see video.h. Ported from foxserver src/av_play.c (the threads, the generations, the packet
// queues, the VideoToolbox decoder pick), cut down to what a theme clip needs and fitted to our mixer.
#include "video.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if SM_VIDEO

#include <math.h>   // presentation code (never sim): isnan, lrint

#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/hwcontext.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>

#define VQ_MAX_BYTES (16 * 1024 * 1024)   // queued packets, both streams
#define VQ_ENOUGH_S 1.0                     // a stream's queue holding this much is full
#define VFQ 4                               // decoded pictures ahead
#define ARING (AU_RATE)                     // the audio ring: 1 s of stereo frames
#define AFILL (AU_RATE / 4)                 // the audio decoder stays this far ahead
#define IO_BUF (64 * 1024)
#define SWS_SLOP 64                         // swscale's SIMD writes past a tight buffer (foxserver av_image.h)
#define BLOCK_WAIT_MS 4000                  // an offline read's wait for the decoders, at most
#define WATCH_MS 300                        // VIDEO_AUTO_PAUSE: unwatched after this long
#define CATCHUP_REF_S 0.5                   // a precise seek decodes only reference frames while this far behind

// The demuxers and decoders a theme clip may use (video.h "Hardening"). The names are libav's: a format
// name lists every alias the demuxer answers to.
static const char kFormats[] = "mov,mp4,m4a,3gp,3g2,mj2,matroska,webm,ogg,mp3,wav";
static const char kCodecs[] = "h264,hevc,vp8,vp9,libvpx,libvpx-vp9,av1,libdav1d,aac,aac_fixed,aac_latm,mp3,mp3float,opus,libopus,"
                              "vorbis,libvorbis,flac,pcm_s16le,pcm_s16be,pcm_s24le,pcm_s32le,pcm_f32le,pcm_u8,pcm_alaw,pcm_mulaw";

// By the library's own names, not the AV_CODEC_ID_* values: a header that doesn't match its library (Homebrew's
// 9.0.1_1 here: its libavcodec numbers VP9, HEVC and AV1 one lower than its headers) would let nothing through,
// or the wrong codec.
static const char *const kCodecNames[] = { "h264", "hevc", "vp8", "vp9", "av1", "aac", "aac_latm", "mp3", "opus", "vorbis", "flac",
                                           "pcm_s16le", "pcm_s16be", "pcm_s24le", "pcm_s32le", "pcm_f32le", "pcm_u8", "pcm_alaw", "pcm_mulaw" };

static bool codec_ok(enum AVCodecID id)
{
    const char *n = avcodec_get_name(id);
    for (size_t i = 0; n && i < sizeof kCodecNames / sizeof kCodecNames[0]; i++)
        if (!strcmp(n, kCodecNames[i])) return true;
    return false;
}

static bool in_list(const char *list, const char *w, size_t n)
{
    for (const char *p = list; *p;) {
        const char *e = strchr(p, ',');
        size_t m = e ? (size_t)(e - p) : strlen(p);
        if (m == n && !strncmp(p, w, n)) return true;
        p += m + (e ? 1 : 0);
    }
    return false;
}

static bool format_ok(const char *name)
{
    // every alias of the demuxer must be one of ours (a demuxer is one entry: "mov,mp4,m4a,...")
    if (!name || !name[0]) return false;
    for (const char *p = name; *p;) {
        const char *e = strchr(p, ',');
        size_t m = e ? (size_t)(e - p) : strlen(p);
        if (!in_list(kFormats, p, m)) return false;
        p += m + (e ? 1 : 0);
    }
    return true;
}

static void av_init_once(void)
{
    static bool done;
    if (done) return;
    done = true;
    av_log_set_level(AV_LOG_ERROR);
}

// --- the byte source and its AVIO (foxserver avp_src, without the ring) --------------------------------

typedef struct Src {
    const u8 *mem;
    FILE *f;
    s64 size, pos;
} Src;

static int io_read(void *opaque, uint8_t *buf, int n)
{
    Src *s = opaque;
    if (s->pos >= s->size || n <= 0) return AVERROR_EOF;
    s64 want = n;
    if (want > s->size - s->pos) want = s->size - s->pos;
    s64 got;
    if (s->mem) {
        memcpy(buf, s->mem + s->pos, (size_t)want);
        got = want;
    } else {
#ifdef _WIN32
        if (_fseeki64(s->f, s->pos, SEEK_SET)) return AVERROR(EIO);
#else
        if (fseeko(s->f, (off_t)s->pos, SEEK_SET)) return AVERROR(EIO);
#endif
        got = (s64)fread(buf, 1, (size_t)want, s->f);
        if (got <= 0) return ferror(s->f) ? AVERROR(EIO) : AVERROR_EOF;
    }
    s->pos += got;
    return (int)got;
}

static int64_t io_seek(void *opaque, int64_t off, int whence)
{
    Src *s = opaque;
    if (whence & AVSEEK_SIZE) return s->size;
    switch (whence & ~AVSEEK_FORCE) {
    case SEEK_SET: s->pos = off; break;
    case SEEK_CUR: s->pos += off; break;
    case SEEK_END: s->pos = s->size + off; break;
    default: return -1;
    }
    if (s->pos < 0) s->pos = 0;
    if (s->pos > s->size) s->pos = s->size;
    return s->pos;
}

// Every nested open (an HLS segment, a concat entry, a mov data reference, an image sequence) is refused:
// a clip is the bytes it was given and nothing else.
static int deny_open(AVFormatContext *s, AVIOContext **pb, const char *url, int flags, AVDictionary **options)
{
    (void)s, (void)pb, (void)flags, (void)options;
    av_log(NULL, AV_LOG_ERROR, "video: refused a nested open (%.60s)\n", url ? url : "");
    return AVERROR(EPERM);
}

typedef struct Input {
    Src src;
    AVIOContext *pb;
    AVFormatContext *ic;
} Input;

static void input_close(Input *in)
{
    if (in->ic) avformat_close_input(&in->ic);
    if (in->pb) {
        av_freep(&in->pb->buffer);
        avio_context_free(&in->pb);
    }
    if (in->src.f) fclose(in->src.f);
    memset(in, 0, sizeof *in);
}

static bool fail_msg(char *err, size_t n, const char *msg)
{
    if (err && n) snprintf(err, n, "%s", msg);
    return false;
}

// Open the container under the whitelists and caps, and read its streams' parameters.
static bool input_open(Input *in, const VideoSource *vs, char *err, size_t errlen)
{
    av_init_once();
    memset(in, 0, sizeof *in);
    if (!vs) return fail_msg(err, errlen, "no source");
    if (vs->bytes) {
        in->src.mem = vs->bytes;
        in->src.size = (s64)vs->len;
    } else if (vs->path) {
        in->src.f = fopen(vs->path, "rb");
        if (!in->src.f) return fail_msg(err, errlen, "can't read the file");
#ifdef _WIN32
        _fseeki64(in->src.f, 0, SEEK_END);
        in->src.size = _ftelli64(in->src.f);
#else
        fseeko(in->src.f, 0, SEEK_END);
        in->src.size = (s64)ftello(in->src.f);
#endif
    } else {
        return fail_msg(err, errlen, "no source");
    }
    if (in->src.size <= 0) {
        input_close(in);
        return fail_msg(err, errlen, "empty");
    }
    if ((u64)in->src.size > VIDEO_MAX_BYTES) {
        input_close(in);
        return fail_msg(err, errlen, "over the size cap");
    }
    AVFormatContext *ic = avformat_alloc_context();
    u8 *buf = av_malloc(IO_BUF);
    in->pb = buf ? avio_alloc_context(buf, IO_BUF, 0, &in->src, io_read, NULL, io_seek) : NULL;
    if (!ic || !in->pb) {
        if (!in->pb) av_free(buf);
        avformat_free_context(ic);
        input_close(in);
        return fail_msg(err, errlen, "out of memory");
    }
    ic->pb = in->pb;
    ic->flags |= AVFMT_FLAG_CUSTOM_IO;
    ic->io_open = deny_open;
    AVDictionary *o = NULL;
    av_dict_set(&o, "protocol_whitelist", "none", 0);
    av_dict_set(&o, "format_whitelist", kFormats, 0);
    av_dict_set(&o, "codec_whitelist", kCodecs, 0);
    av_dict_set(&o, "enable_drefs", "0", 0);   // mov: never follow a data reference to another file
    av_dict_set(&o, "max_streams", "16", 0);
    int r = avformat_open_input(&ic, "", NULL, &o);   // (no name: the content alone says what it is)
    av_dict_free(&o);
    if (r < 0) { // ic is freed by avformat_open_input
        char e[96];
        av_strerror(r, e, sizeof e);
        input_close(in);
        if (err) snprintf(err, errlen, "not a clip the whitelists take (%s)", e);
        return false;
    }
    in->ic = ic;
    if (!format_ok(ic->iformat ? ic->iformat->name : NULL)) {
        input_close(in);
        return fail_msg(err, errlen, "format not allowed");
    }
    if (avformat_find_stream_info(ic, NULL) < 0) {
        input_close(in);
        return fail_msg(err, errlen, "unreadable streams");
    }
    f64 dur = ic->duration > 0 ? (f64)ic->duration / AV_TIME_BASE : 0.0;
    if (dur > VIDEO_MAX_SECONDS) {
        input_close(in);
        return fail_msg(err, errlen, "longer than the cap");
    }
    for (u32 i = 0; i < ic->nb_streams; i++) {
        const AVCodecParameters *cp = ic->streams[i]->codecpar;
        if (cp->codec_type == AVMEDIA_TYPE_VIDEO && !(ic->streams[i]->disposition & AV_DISPOSITION_ATTACHED_PIC) &&
            (cp->width > VIDEO_MAX_W || cp->height > VIDEO_MAX_H || cp->width < 0 || cp->height < 0)) {
            input_close(in);
            return fail_msg(err, errlen, "larger than 4K");
        }
    }
    return true;
}

static s32 best_stream(AVFormatContext *ic, enum AVMediaType t)
{
    s32 i = av_find_best_stream(ic, t, -1, -1, NULL, 0);
    if (i < 0) return -1;
    const AVStream *st = ic->streams[i];
    if (t == AVMEDIA_TYPE_VIDEO && (st->disposition & AV_DISPOSITION_ATTACHED_PIC)) return -1;   // cover art isn't a clip
    if (!codec_ok(st->codecpar->codec_id)) return -1;
    if (t == AVMEDIA_TYPE_VIDEO && (st->codecpar->width <= 0 || st->codecpar->height <= 0)) return -1;
    return i;
}

#if defined(__APPLE__)
// foxserver av_play.c avp_pick_decoder: avcodec_find_decoder takes the first registration for an id (for AV1,
// libdav1d: software only), so when the OS says the hardware decodes the codec, take a decoder that can reach
// VideoToolbox. Declared, not included, as there.
extern unsigned char VTIsHardwareDecodeSupported(u32 codec_type);
extern void VTRegisterSupplementalVideoDecoderIfAvailable(u32 codec_type);

static bool vt_decodes(enum AVCodecID id)
{
    static bool registered;
    if (!registered) {
        registered = true;
        VTRegisterSupplementalVideoDecoderIfAvailable(0x76703039u);   // 'vp09'
        VTRegisterSupplementalVideoDecoderIfAvailable(0x61763031u);   // 'av01'
    }
    static const struct { const char *name; u32 vt; } kVt[] = { { "av1", 0x61763031u }, { "vp9", 0x76703039u }, { "hevc", 0x68766331u }, { "h264", 0x61766331u } };
    const char *n = avcodec_get_name(id);   // (by name: see codec_ok)
    for (size_t i = 0; n && i < sizeof kVt / sizeof kVt[0]; i++)
        if (!strcmp(n, kVt[i].name)) return VTIsHardwareDecodeSupported(kVt[i].vt) != 0;
    return false;
}
#define HW_TYPE AV_HWDEVICE_TYPE_VIDEOTOOLBOX
#elif defined(_WIN32)
#define HW_TYPE AV_HWDEVICE_TYPE_D3D11VA
#endif

static const AVCodec *pick_decoder(enum AVCodecID id, bool hw)
{
#ifdef HW_TYPE
#if defined(__APPLE__)
    if (hw && !vt_decodes(id)) hw = false;
#endif
    if (hw) {
        void *it = NULL;
        const AVCodec *c;
        while ((c = av_codec_iterate(&it))) {
            if (c->id != id || !av_codec_is_decoder(c)) continue;
            for (s32 i = 0;; i++) {
                const AVCodecHWConfig *cfg = avcodec_get_hw_config(c, i);
                if (!cfg) break;
                if (cfg->device_type == HW_TYPE && (cfg->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX)) return c;
            }
        }
    }
#endif
    (void)hw;
    return avcodec_find_decoder(id);
}

// A decoder for a stream, under the codec whitelist. hw: try the platform's hardware decoder.
static AVCodecContext *open_decoder(AVStream *st, bool hw, char *name, size_t nn)
{
    if (!codec_ok(st->codecpar->codec_id)) return NULL;
    AVCodecContext *c = avcodec_alloc_context3(NULL);
    if (!c) return NULL;
    if (avcodec_parameters_to_context(c, st->codecpar) < 0) goto fail;
    c->pkt_timebase = st->time_base;
    const AVCodec *codec = pick_decoder(c->codec_id, hw);
    if (!codec) goto fail;
#ifdef HW_TYPE
    if (hw && avcodec_get_hw_config(codec, 0) && av_hwdevice_ctx_create(&c->hw_device_ctx, HW_TYPE, NULL, NULL, 0) < 0)
        c->hw_device_ctx = NULL;
#endif
    AVDictionary *o = NULL;
    av_dict_set(&o, "threads", "auto", 0);
    av_dict_set(&o, "codec_whitelist", kCodecs, 0);
    int r = avcodec_open2(c, codec, &o);
    av_dict_free(&o);
    if (r < 0) {
        char e[96];
        av_strerror(r, e, sizeof e);
        SDL_Log("video: the %s decoder doesn't open (%s)", codec->name, e);
        goto fail;
    }
    if (name) snprintf(name, nn, "%s", codec->name);
    return c;
fail:
    avcodec_free_context(&c);
    return NULL;
}

// --- the player ------------------------------------------------------------------------------------------

// A queued packet, or a loop marker (pkt NULL): the pass that just ended was `pass` seconds long.
typedef struct QEnt {
    AVPacket *pkt;
    s32 gen;
    f64 pass;
} QEnt;

typedef struct PktQ {
    QEnt *e;
    s32 cap, r, n;
    s64 bytes;
    f64 dur;   // seconds queued
} PktQ;

typedef struct Pic {
    u8 *rgba;
    f32 *luma;
    f64 pts;
    s32 gen;
} Pic;

struct Video {
    // immutable after open
    Input in;
    AVFormatContext *ic;
    s32 vidx, aidx;
    AVCodecContext *vctx, *actx;
    f64 v_tb, a_tb, start, duration, frame_dur;
    u32 flags, out_w, out_h;
    f32 picture_delay;
    char decoder[24];
    SDL_Mutex *mu;
    SDL_Condition *c_demux, *c_adec, *c_vdec, *c_fill;
    SDL_Thread *demux_t, *adec_t, *vdec_t;
    // under mu
    bool abort, failed, loop, paused, blocking;
    s32 gen;
    bool seek_req;
    f64 seek_target;
    f64 v_target, a_target;   // a precise seek's catch-up targets (NAN none)
    PktQ aq, vq;
    bool demux_eof, a_eof, v_eof;
    f64 pass_end[2];          // this pass's end (s, from its start) per stream: 0 video, 1 audio
    s16 *ring;                // the audio: stereo s16 at AU_RATE
    u32 ring_r, ring_n;
    f32 gain;
    Pic fq[VFQ];
    s32 fq_r, fq_n;
    // the clock: position pos0 at t0 (the caller's milliseconds), running unless paused or not started
    bool started;
    f64 pos0;
    u64 t0, now;
    u64 watched;              // when video_picture was last asked (VIDEO_AUTO_PAUSE)
    bool auto_paused;
    // the picture shown (the caller's thread)
    Pic disp;
    bool disp_valid;
    s32 disp_gen;
    u32 serial;
    VideoStats st;
};

static void q_init(PktQ *q)
{
    q->cap = 64;
    q->e = calloc((size_t)q->cap, sizeof *q->e);
}

static void q_flush(PktQ *q)
{
    for (s32 i = 0; i < q->n; i++) av_packet_free(&q->e[(q->r + i) % q->cap].pkt);
    q->r = q->n = 0;
    q->bytes = 0;
    q->dur = 0;
}

static void q_put(PktQ *q, AVPacket *pkt, s32 gen, f64 pass, f64 dur)
{
    if (q->n == q->cap) {
        QEnt *e = calloc((size_t)q->cap * 2, sizeof *e);
        for (s32 i = 0; i < q->n; i++) e[i] = q->e[(q->r + i) % q->cap];
        free(q->e);
        q->e = e;
        q->r = 0;
        q->cap *= 2;
    }
    QEnt *e = &q->e[(q->r + q->n++) % q->cap];
    e->pkt = NULL;
    if (pkt) {
        e->pkt = av_packet_alloc();
        if (e->pkt) av_packet_move_ref(e->pkt, pkt);
        q->bytes += e->pkt ? e->pkt->size : 0;
        q->dur += dur;
    }
    e->gen = gen;
    e->pass = pass;
}

// 1: an entry, 0: the end (once per generation), -1: abort. (foxserver avp_get_packet)
static s32 q_get(Video *v, PktQ *q, QEnt *out, SDL_Condition *c, s32 drained_gen)
{
    SDL_LockMutex(v->mu);
    for (;;) {
        if (v->abort) {
            SDL_UnlockMutex(v->mu);
            return -1;
        }
        if (q->n) {
            *out = q->e[q->r];
            q->e[q->r].pkt = NULL;
            q->r = (q->r + 1) % q->cap;
            q->n--;
            if (out->pkt) {
                q->bytes -= out->pkt->size;
                f64 d = out->pkt->duration > 0 ? (f64)out->pkt->duration * (q == &v->aq ? v->a_tb : v->v_tb) : 0.0;
                q->dur = q->dur - d > 0 ? q->dur - d : 0;
            }
            SDL_SignalCondition(v->c_demux);
            SDL_UnlockMutex(v->mu);
            return 1;
        }
        if (v->demux_eof && !v->seek_req && drained_gen != v->gen) {
            out->gen = v->gen;
            out->pkt = NULL;
            SDL_UnlockMutex(v->mu);
            return 0;
        }
        SDL_WaitCondition(c, v->mu);
    }
}

static void set_failed(Video *v, const char *why)
{
    SDL_LockMutex(v->mu);
    if (!v->failed) SDL_Log("video: %s: the clip is no use (its fallback plays)", why);
    v->failed = true;
    SDL_BroadcastCondition(v->c_fill);
    SDL_UnlockMutex(v->mu);
}

// --- demux -------------------------------------------------------------------------------------------

static bool q_full(Video *v)
{
    if (v->aq.bytes + v->vq.bytes > VQ_MAX_BYTES) return true;
    bool a = v->aidx < 0 || (v->aq.n > 20 && v->aq.dur > VQ_ENOUGH_S);
    bool p = v->vidx < 0 || (v->vq.n > 20 && v->vq.dur > VQ_ENOUGH_S);
    return a && p;
}

static int demux_thread(void *arg)
{
    Video *v = arg;
    AVPacket *pkt = av_packet_alloc();
    while (pkt) {
        SDL_LockMutex(v->mu);
        if (v->abort) {
            SDL_UnlockMutex(v->mu);
            break;
        }
        if (v->seek_req) {
            f64 target = v->seek_target;
            v->seek_req = false;
            SDL_UnlockMutex(v->mu);
            int64_t ts = (int64_t)((target + v->start) * AV_TIME_BASE);
            int r = avformat_seek_file(v->ic, -1, INT64_MIN, ts, ts, AVSEEK_FLAG_BACKWARD);
            SDL_LockMutex(v->mu);
            q_flush(&v->aq);
            q_flush(&v->vq);
            v->demux_eof = v->a_eof = v->v_eof = false;
            v->pass_end[0] = v->pass_end[1] = 0;
            if (r < 0 && !v->failed) SDL_Log("video: a seek failed");
            SDL_SignalCondition(v->c_adec);
            SDL_SignalCondition(v->c_vdec);
            SDL_UnlockMutex(v->mu);
            continue;
        }
        if (q_full(v) || v->demux_eof || v->failed) {
            SDL_WaitConditionTimeout(v->c_demux, v->mu, v->demux_eof ? 100 : 10);
            SDL_UnlockMutex(v->mu);
            continue;
        }
        SDL_UnlockMutex(v->mu);
        int r = av_read_frame(v->ic, pkt);
        bool eof = r == AVERROR_EOF || (r < 0 && avio_feof(v->ic->pb));
        if (r >= 0 && (pkt->stream_index == v->vidx || pkt->stream_index == v->aidx)) {
            AVStream *st = v->ic->streams[pkt->stream_index];
            int64_t t = pkt->pts != AV_NOPTS_VALUE ? pkt->pts : pkt->dts;
            if (t != AV_NOPTS_VALUE && (f64)t * av_q2d(st->time_base) - v->start > VIDEO_MAX_SECONDS) {   // (duration unknown at open)
                av_packet_unref(pkt);
                eof = true;
                r = AVERROR_EOF;
            }
        }
        if (r < 0 && !eof) {
            set_failed(v, "a read error");
            continue;
        }
        if (eof) {
            SDL_LockMutex(v->mu);
            bool loop = v->loop && !v->seek_req;
            f64 pass = v->pass_end[0] > v->pass_end[1] ? v->pass_end[0] : v->pass_end[1];
            if (pass <= 0.0) pass = v->duration;
            if (loop && pass > 0.05) {
                // the next pass: a marker in each queue (the decoders drain, flush and add the pass to their
                // timeline), then the first packet again
                if (v->aidx >= 0) q_put(&v->aq, NULL, v->gen, pass, 0), SDL_SignalCondition(v->c_adec);
                if (v->vidx >= 0) q_put(&v->vq, NULL, v->gen, pass, 0), SDL_SignalCondition(v->c_vdec);
                v->pass_end[0] = v->pass_end[1] = 0;
                v->st.loops++;
                SDL_UnlockMutex(v->mu);
                int64_t ts = (int64_t)(v->start * AV_TIME_BASE);
                if (avformat_seek_file(v->ic, -1, INT64_MIN, ts, ts, 0) >= 0) continue;
                SDL_LockMutex(v->mu);
            }
            v->demux_eof = true;
            SDL_SignalCondition(v->c_adec);
            SDL_SignalCondition(v->c_vdec);
            SDL_UnlockMutex(v->mu);
            continue;
        }
        SDL_LockMutex(v->mu);
        s32 k = pkt->stream_index == v->vidx ? 0 : pkt->stream_index == v->aidx ? 1 : -1;
        if (k < 0 || v->seek_req) { // another stream, or a seek is coming: these bytes are from before it
            av_packet_unref(pkt);
            SDL_UnlockMutex(v->mu);
            continue;
        }
        f64 tb = k ? v->a_tb : v->v_tb;
        int64_t t = pkt->pts != AV_NOPTS_VALUE ? pkt->pts : pkt->dts;
        f64 d = pkt->duration > 0 ? (f64)pkt->duration * tb : 0.0;
        if (t != AV_NOPTS_VALUE) {
            f64 end = (f64)t * tb - v->start + d;
            if (end > v->pass_end[k]) v->pass_end[k] = end;
        }
        q_put(k ? &v->aq : &v->vq, pkt, v->gen, 0, d);
        SDL_SignalCondition(k ? v->c_adec : v->c_vdec);
        SDL_UnlockMutex(v->mu);
    }
    av_packet_free(&pkt);
    return 0;
}

// --- audio decode --------------------------------------------------------------------------------------

typedef struct ADec {
    Video *v;
    AVFrame *frame;
    SwrContext *swr;
    s32 sw_rate, sw_fmt;
    AVChannelLayout sw_layout;
    s16 *out;
    s32 out_cap;
    s32 gen;
    f64 offset;     // the timeline's start of this pass
    u64 pass_frames;   // frames pushed this pass
} ADec;

// Push stereo frames into the ring, waiting for room; false if the generation moved on (or abort).
static bool ring_push(ADec *a, const s16 *pcm, u32 frames)
{
    Video *v = a->v;
    SDL_LockMutex(v->mu);
    while (frames) {
        while (!v->abort && a->gen == v->gen && !v->seek_req && v->ring_n >= AFILL + (v->blocking ? 0 : AFILL))
            SDL_WaitConditionTimeout(v->c_adec, v->mu, 30);
        if (v->abort || a->gen != v->gen || v->seek_req) {
            SDL_UnlockMutex(v->mu);
            return false;
        }
        u32 room = ARING - v->ring_n, n = frames < room ? frames : room;
        for (u32 i = 0; i < n; i++) {
            u32 w = (v->ring_r + v->ring_n + i) % ARING;
            if (pcm) {
                v->ring[2 * w] = pcm[2 * i];
                v->ring[2 * w + 1] = pcm[2 * i + 1];
            } else {
                v->ring[2 * w] = v->ring[2 * w + 1] = 0;
            }
        }
        v->ring_n += n;
        a->pass_frames += n;
        if (pcm) pcm += 2 * n;
        frames -= n;
        SDL_BroadcastCondition(v->c_fill);
    }
    SDL_UnlockMutex(v->mu);
    return true;
}

static bool adec_frame(ADec *a, AVFrame *f)
{
    Video *v = a->v;
    f64 pts = f->pts != AV_NOPTS_VALUE ? (f64)f->pts * v->a_tb - v->start + a->offset : NAN;
    s32 skip = 0;
    SDL_LockMutex(v->mu);
    f64 at = a->gen == v->gen ? v->a_target : NAN;
    SDL_UnlockMutex(v->mu);
    if (!isnan(at) && !isnan(pts)) {
        f64 dur = (f64)f->nb_samples / (f->sample_rate > 0 ? f->sample_rate : 1);
        if (pts + dur <= at) return true;
        if (pts < at) skip = (s32)((at - pts) * AU_RATE);
        SDL_LockMutex(v->mu);
        if (a->gen == v->gen) v->a_target = NAN;
        SDL_UnlockMutex(v->mu);
    }
    if (!a->swr || f->sample_rate != a->sw_rate || f->format != a->sw_fmt || av_channel_layout_compare(&f->ch_layout, &a->sw_layout)) {
        swr_free(&a->swr);
        AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
        if (swr_alloc_set_opts2(&a->swr, &stereo, AV_SAMPLE_FMT_S16, AU_RATE, &f->ch_layout, f->format, f->sample_rate, 0, NULL) < 0 ||
            swr_init(a->swr) < 0) {
            swr_free(&a->swr);
            return false;
        }
        a->sw_rate = f->sample_rate;
        a->sw_fmt = f->format;
        av_channel_layout_uninit(&a->sw_layout);
        av_channel_layout_copy(&a->sw_layout, &f->ch_layout);
    }
    s32 max = (s32)av_rescale_rnd(swr_get_delay(a->swr, f->sample_rate) + f->nb_samples, AU_RATE, f->sample_rate, AV_ROUND_UP) + 64;
    if (max > a->out_cap) {
        free(a->out);
        a->out = malloc((size_t)max * 2 * sizeof(s16));
        a->out_cap = a->out ? max : 0;
        if (!a->out) return false;
    }
    u8 *o = (u8 *)a->out;
    s32 n = swr_convert(a->swr, &o, max, (const uint8_t **)f->extended_data, f->nb_samples);
    if (n < 0) return false;
    if (skip >= n) return true;
    return ring_push(a, a->out + 2 * skip, (u32)(n - skip)) || true;
}

// Send one packet (NULL: drain) and handle what comes out. False on a decode error.
static bool adec_send(ADec *a, AVPacket *pkt)
{
    Video *v = a->v;
    for (bool again = true; again;) {
        int s = avcodec_send_packet(v->actx, pkt);
        again = s == AVERROR(EAGAIN);
        if (s < 0 && s != AVERROR(EAGAIN) && s != AVERROR_EOF) return false;
        for (;;) {
            int r = avcodec_receive_frame(v->actx, a->frame);
            if (r == AVERROR(EAGAIN) || r == AVERROR_EOF) break;
            if (r < 0) return false;
            bool ok = adec_frame(a, a->frame);
            av_frame_unref(a->frame);
            if (!ok) return false;
        }
    }
    return true;
}

static int adec_thread(void *arg)
{
    ADec a = { arg, av_frame_alloc(), NULL, 0, -1, { 0 }, NULL, 0, -1, 0, 0 };
    Video *v = a.v;
    s32 drained = -1;
    while (a.frame) {
        QEnt e;
        s32 r = q_get(v, &v->aq, &e, v->c_adec, drained);
        if (r < 0) break;
        if (r == 1 && e.gen != a.gen) {
            avcodec_flush_buffers(v->actx);
            swr_free(&a.swr);
            a.gen = e.gen;
            a.offset = 0;
            a.pass_frames = 0;
        }
        bool ok = true;
        if (r == 0) {
            drained = e.gen;
            ok = adec_send(&a, NULL);
            avcodec_flush_buffers(v->actx);
            SDL_LockMutex(v->mu);
            if (e.gen == v->gen) v->a_eof = true;
            SDL_BroadcastCondition(v->c_fill);
            SDL_UnlockMutex(v->mu);
        } else if (!e.pkt) { // a loop: drain this pass, pad it to its length, and go on from its end
            ok = adec_send(&a, NULL);
            avcodec_flush_buffers(v->actx);
            u64 want = (u64)(e.pass * AU_RATE);
            if (want > a.pass_frames && want - a.pass_frames < (u64)AU_RATE) ring_push(&a, NULL, (u32)(want - a.pass_frames));
            a.offset += e.pass;
            a.pass_frames = 0;
        } else {
            ok = adec_send(&a, e.pkt);
            av_packet_free(&e.pkt);
        }
        if (!ok) set_failed(v, "an audio decode error");
    }
    av_frame_free(&a.frame);
    swr_free(&a.swr);
    av_channel_layout_uninit(&a.sw_layout);
    free(a.out);
    return 0;
}

// --- video decode --------------------------------------------------------------------------------------

typedef struct VDec {
    Video *v;
    AVFrame *frame, *sw;
    struct SwsContext *sws;
    s32 gen;
    f64 offset;
    bool logged;
} VDec;

static void luma_map(const Video *v, const u8 *rgba, f32 *out)
{
    // box averages, sampled on a 4x4 grid per cell (sRGB values, as the CSS's image map is)
    for (u32 y = 0; y < VIDEO_LUMA_H; y++)
        for (u32 x = 0; x < VIDEO_LUMA_W; x++) {
            u32 x0 = x * v->out_w / VIDEO_LUMA_W, x1 = (x + 1) * v->out_w / VIDEO_LUMA_W;
            u32 y0 = y * v->out_h / VIDEO_LUMA_H, y1 = (y + 1) * v->out_h / VIDEO_LUMA_H;
            if (x1 <= x0) x1 = x0 + 1;
            if (y1 <= y0) y1 = y0 + 1;
            u32 sum = 0, cnt = 0;
            for (u32 j = 0; j < 4; j++)
                for (u32 i = 0; i < 4; i++) {
                    u32 xx = x0 + (x1 - x0) * i / 4, yy = y0 + (y1 - y0) * j / 4;
                    if (xx >= v->out_w) xx = v->out_w - 1;
                    if (yy >= v->out_h) yy = v->out_h - 1;
                    const u8 *p = rgba + ((size_t)yy * v->out_w + xx) * 4;
                    sum += 54u * p[0] + 183u * p[1] + 19u * p[2];   // 0.2126, 0.7152, 0.0722 in 256ths
                    cnt++;
                }
            out[y * VIDEO_LUMA_W + x] = (f32)sum / (f32)(cnt * 256u * 255u);
        }
}

static bool vdec_frame(VDec *d, AVFrame *f)
{
    Video *v = d->v;
    if (f->hw_frames_ctx) { // VideoToolbox / D3D11VA: the picture comes back to memory (NV12)
        if (av_hwframe_transfer_data(d->sw, f, 0) < 0) return false;
        av_frame_copy_props(d->sw, f);
        av_frame_unref(f);
        av_frame_move_ref(f, d->sw);
        if (!d->logged) v->st.hardware = true;
    }
    d->logged = true;
    int64_t ts = f->best_effort_timestamp;
    f64 pts = ts != AV_NOPTS_VALUE ? (f64)ts * v->v_tb - v->start + d->offset : NAN;
    SDL_LockMutex(v->mu);
    f64 vt = d->gen == v->gen ? v->v_target : NAN;
    SDL_UnlockMutex(v->mu);
    if (!isnan(vt) && !isnan(pts)) {
        enum AVDiscard want = pts < vt - CATCHUP_REF_S ? AVDISCARD_NONREF : AVDISCARD_DEFAULT;
        if (v->vctx->skip_frame != want) v->vctx->skip_frame = want;
        if (pts + v->frame_dur <= vt + 1e-6) return true;   // over before the target: never shown
        v->vctx->skip_frame = AVDISCARD_DEFAULT;
        SDL_LockMutex(v->mu);
        if (d->gen == v->gen) v->v_target = NAN;
        SDL_UnlockMutex(v->mu);
    }
    if (f->width <= 0 || f->height <= 0 || f->width > VIDEO_MAX_W || f->height > VIDEO_MAX_H) return false;
    // a slot: the one after the queued pictures (it stays ours until committed, whatever the reader takes)
    SDL_LockMutex(v->mu);
    while (!v->abort && d->gen == v->gen && v->fq_n >= VFQ) SDL_WaitCondition(v->c_vdec, v->mu);
    if (v->abort || d->gen != v->gen) {
        SDL_UnlockMutex(v->mu);
        return true;
    }
    Pic *p = &v->fq[(v->fq_r + v->fq_n) % VFQ];
    SDL_UnlockMutex(v->mu);
    d->sws = sws_getCachedContext(d->sws, f->width, f->height, f->format, (int)v->out_w, (int)v->out_h, AV_PIX_FMT_RGBA, SWS_BILINEAR,
                                  NULL, NULL, NULL);
    if (!d->sws) return false;
    u8 *dst[4] = { p->rgba, NULL, NULL, NULL };
    int ls[4] = { (int)v->out_w * 4, 0, 0, 0 };
    if (sws_scale(d->sws, (const uint8_t *const *)f->data, f->linesize, 0, f->height, dst, ls) <= 0) return false;
    if (v->flags & VIDEO_LUMA) luma_map(v, p->rgba, p->luma);
    SDL_LockMutex(v->mu);
    if (!v->abort && d->gen == v->gen) {
        p->pts = isnan(pts) ? (v->disp_valid ? v->disp.pts + v->frame_dur : 0.0) : pts;
        p->gen = d->gen;
        v->fq_n++;
        SDL_BroadcastCondition(v->c_fill);
    }
    SDL_UnlockMutex(v->mu);
    return true;
}

static bool vdec_send(VDec *d, AVPacket *pkt)
{
    Video *v = d->v;
    for (bool again = true; again;) {
        int s = avcodec_send_packet(v->vctx, pkt);
        again = s == AVERROR(EAGAIN);
        if (s < 0 && s != AVERROR(EAGAIN) && s != AVERROR_EOF) return false;
        for (;;) {
            int r = avcodec_receive_frame(v->vctx, d->frame);
            if (r == AVERROR(EAGAIN) || r == AVERROR_EOF) break;
            if (r < 0) return false;
            bool ok = vdec_frame(d, d->frame);
            av_frame_unref(d->frame);
            if (!ok) return false;
        }
    }
    return true;
}

static int vdec_thread(void *arg)
{
    VDec d = { arg, av_frame_alloc(), av_frame_alloc(), NULL, -1, 0, false };
    Video *v = d.v;
    s32 drained = -1;
    while (d.frame && d.sw) {
        QEnt e;
        s32 r = q_get(v, &v->vq, &e, v->c_vdec, drained);
        if (r < 0) break;
        if (r == 1 && e.gen != d.gen) {
            avcodec_flush_buffers(v->vctx);
            v->vctx->skip_frame = AVDISCARD_DEFAULT;
            d.gen = e.gen;
            d.offset = 0;
        }
        bool ok = true;
        if (r == 0) {
            drained = e.gen;
            ok = vdec_send(&d, NULL);
            avcodec_flush_buffers(v->vctx);
            SDL_LockMutex(v->mu);
            if (e.gen == v->gen) v->v_eof = true;
            SDL_BroadcastCondition(v->c_fill);
            SDL_UnlockMutex(v->mu);
        } else if (!e.pkt) {
            ok = vdec_send(&d, NULL);
            avcodec_flush_buffers(v->vctx);
            d.offset += e.pass;
        } else {
            ok = vdec_send(&d, e.pkt);
            av_packet_free(&e.pkt);
        }
        if (!ok) set_failed(v, "a picture decode error");
    }
    av_frame_free(&d.frame);
    av_frame_free(&d.sw);
    sws_freeContext(d.sws);
    return 0;
}

// --- open / close --------------------------------------------------------------------------------------

bool video_available(void) { return true; }

const char *video_version(void)
{
    static char s[64];
    if (!s[0])
        snprintf(s, sizeof s, "libavformat %u.%u, libavcodec %u.%u", avformat_version() >> 16, (avformat_version() >> 8) & 0xFF,
                 avcodec_version() >> 16, (avcodec_version() >> 8) & 0xFF);
    return s;
}

bool video_probe(const VideoSource *src, VideoInfo *out, char *err, size_t errlen)
{
    memset(out, 0, sizeof *out);
    Input in;
    if (!input_open(&in, src, err, errlen)) return false;
    s32 vi = best_stream(in.ic, AVMEDIA_TYPE_VIDEO), ai = best_stream(in.ic, AVMEDIA_TYPE_AUDIO);
    snprintf(out->format, sizeof out->format, "%s", in.ic->iformat->name);
    if (vi >= 0) {
        const AVCodecParameters *cp = in.ic->streams[vi]->codecpar;
        out->picture = true;
        out->w = (u32)cp->width;
        out->h = (u32)cp->height;
        snprintf(out->vcodec, sizeof out->vcodec, "%s", avcodec_get_name(cp->codec_id));
    }
    if (ai >= 0) {
        out->audio = true;
        snprintf(out->acodec, sizeof out->acodec, "%s", avcodec_get_name(in.ic->streams[ai]->codecpar->codec_id));
    }
    out->duration = in.ic->duration > 0 ? (f64)in.ic->duration / AV_TIME_BASE : 0.0;
    input_close(&in);
    if (!out->picture && !out->audio) return fail_msg(err, errlen, "no stream it may decode");
    return true;
}

s16 *video_decode_audio(const VideoSource *src, f64 max_seconds, u32 *frames)
{
    *frames = 0;
    Input in;
    if (!input_open(&in, src, NULL, 0)) return NULL;
    s32 ai = best_stream(in.ic, AVMEDIA_TYPE_AUDIO);
    AVCodecContext *c = ai >= 0 ? open_decoder(in.ic->streams[ai], false, NULL, 0) : NULL;
    if (!c) {
        input_close(&in);
        return NULL;
    }
    for (u32 i = 0; i < in.ic->nb_streams; i++) in.ic->streams[i]->discard = (s32)i == ai ? AVDISCARD_DEFAULT : AVDISCARD_ALL;
    u32 cap = (u32)(max_seconds * AU_RATE) + 1;
    s16 *pcm = malloc((size_t)cap * 2 * sizeof(s16));
    AVPacket *pkt = av_packet_alloc();
    AVFrame *f = av_frame_alloc();
    SwrContext *swr = NULL;
    AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
    s16 *tmp = NULL;
    s32 tmp_cap = 0;
    u32 n = 0;
    bool bad = !pcm || !pkt || !f, done = false;
    while (!bad && !done && n < cap) {
        int r = av_read_frame(in.ic, pkt);
        if (r < 0 && r != AVERROR_EOF && !avio_feof(in.ic->pb)) bad = true;
        if (r >= 0 && pkt->stream_index != ai) {
            av_packet_unref(pkt);
            continue;
        }
        done = r < 0;
        int s = avcodec_send_packet(c, r >= 0 ? pkt : NULL);
        av_packet_unref(pkt);
        if (s < 0 && s != AVERROR(EAGAIN) && s != AVERROR_EOF) bad = true;
        while (!bad && avcodec_receive_frame(c, f) == 0) {
            if (!swr && (swr_alloc_set_opts2(&swr, &stereo, AV_SAMPLE_FMT_S16, AU_RATE, &f->ch_layout, f->format, f->sample_rate, 0, NULL) < 0 ||
                         swr_init(swr) < 0)) {
                bad = true;
                break;
            }
            s32 max = (s32)av_rescale_rnd(swr_get_delay(swr, f->sample_rate) + f->nb_samples, AU_RATE, f->sample_rate, AV_ROUND_UP) + 64;
            if (max > tmp_cap) {
                free(tmp);
                tmp = malloc((size_t)max * 4);
                tmp_cap = tmp ? max : 0;
            }
            u8 *o = (u8 *)tmp;
            s32 got = tmp ? swr_convert(swr, &o, max, (const uint8_t **)f->extended_data, f->nb_samples) : -1;
            av_frame_unref(f);
            if (got < 0) {
                bad = true;
                break;
            }
            u32 take = (u32)got < cap - n ? (u32)got : cap - n;
            memcpy(pcm + 2 * n, tmp, (size_t)take * 4);
            n += take;
        }
    }
    free(tmp);
    swr_free(&swr);
    av_frame_free(&f);
    av_packet_free(&pkt);
    avcodec_free_context(&c);
    input_close(&in);
    if (bad || !n) {
        free(pcm);
        return NULL;
    }
    *frames = n;
    return pcm;
}

Video *video_open(const VideoSource *src, const VideoOpen *o, char *err, size_t errlen)
{
    Video *v = calloc(1, sizeof *v);
    if (!v) return NULL;
    if (!input_open(&v->in, src, err, errlen)) {
        free(v);
        return NULL;
    }
    v->ic = v->in.ic;
    v->flags = o ? o->flags : (VIDEO_PICTURE | VIDEO_AUDIO);
    v->gain = o && o->gain > 0.0F ? o->gain : 1.0F;
    v->picture_delay = o ? o->picture_delay : 0.0F;
    v->loop = (v->flags & VIDEO_LOOP) != 0;
    v->vidx = (v->flags & VIDEO_PICTURE) ? best_stream(v->ic, AVMEDIA_TYPE_VIDEO) : -1;
    v->aidx = (v->flags & VIDEO_AUDIO) ? best_stream(v->ic, AVMEDIA_TYPE_AUDIO) : -1;
    v->v_target = v->a_target = NAN;
    for (u32 i = 0; i < v->ic->nb_streams; i++)
        v->ic->streams[i]->discard = ((s32)i == v->vidx || (s32)i == v->aidx) ? AVDISCARD_DEFAULT : AVDISCARD_ALL;
    if (v->vidx >= 0) {
        AVStream *st = v->ic->streams[v->vidx];
        v->vctx = open_decoder(st, true, v->decoder, sizeof v->decoder);
        if (!v->vctx) v->vidx = -1;
        else {
            v->v_tb = av_q2d(st->time_base);
            AVRational fr = av_guess_frame_rate(v->ic, st, NULL);
            v->frame_dur = fr.num > 0 && fr.den > 0 ? (f64)fr.den / fr.num : 1.0 / 30.0;
            u32 mw = o && o->max_w ? o->max_w : 1280, mh = o && o->max_h ? o->max_h : 720;
            f64 s = 1.0, w = st->codecpar->width, h = st->codecpar->height;
            if (w > mw) s = mw / w;
            if (h * s > mh) s = mh / h;
            v->out_w = ((u32)(w * s + 0.5) + 1u) & ~1u;
            v->out_h = ((u32)(h * s + 0.5) + 1u) & ~1u;
            if (v->out_w < 2) v->out_w = 2;
            if (v->out_h < 2) v->out_h = 2;
        }
    }
    if (v->aidx >= 0) {
        AVStream *st = v->ic->streams[v->aidx];
        char an[24];
        v->actx = open_decoder(st, false, an, sizeof an);
        if (!v->actx) v->aidx = -1;
        else v->a_tb = av_q2d(st->time_base);
        if (v->vidx < 0 && v->actx) snprintf(v->decoder, sizeof v->decoder, "%s", an);
    }
    if (v->vidx < 0 && v->aidx < 0) {
        fail_msg(err, errlen, (v->flags & VIDEO_PICTURE) && !(v->flags & VIDEO_AUDIO) ? "no picture it may decode" : "no stream it may decode");
        avcodec_free_context(&v->vctx);
        avcodec_free_context(&v->actx);
        input_close(&v->in);
        free(v);
        return NULL;
    }
    v->start = v->ic->start_time != AV_NOPTS_VALUE ? (f64)v->ic->start_time / AV_TIME_BASE : 0.0;
    v->duration = v->ic->duration > 0 ? (f64)v->ic->duration / AV_TIME_BASE : 0.0;
    snprintf(v->st.decoder, sizeof v->st.decoder, "%s", v->decoder);
    v->mu = SDL_CreateMutex();
    v->c_demux = SDL_CreateCondition();
    v->c_adec = SDL_CreateCondition();
    v->c_vdec = SDL_CreateCondition();
    v->c_fill = SDL_CreateCondition();
    q_init(&v->aq);
    q_init(&v->vq);
    if (v->aidx >= 0) v->ring = calloc((size_t)ARING * 2, sizeof(s16));
    size_t px = (size_t)v->out_w * v->out_h * 4 + SWS_SLOP;
    for (s32 i = 0; v->vidx >= 0 && i <= VFQ; i++) {
        Pic *p = i < VFQ ? &v->fq[i] : &v->disp;
        p->rgba = malloc(px);
        if (v->flags & VIDEO_LUMA) p->luma = calloc(VIDEO_LUMA_W * VIDEO_LUMA_H, sizeof(f32));
    }
    v->demux_t = SDL_CreateThread(demux_thread, "video_demux", v);
    if (v->aidx >= 0) v->adec_t = SDL_CreateThread(adec_thread, "video_adec", v);
    if (v->vidx >= 0) v->vdec_t = SDL_CreateThread(vdec_thread, "video_vdec", v);
    return v;
}

void video_close(Video *v)
{
    if (!v) return;
    SDL_LockMutex(v->mu);
    v->abort = true;
    SDL_BroadcastCondition(v->c_demux);
    SDL_BroadcastCondition(v->c_adec);
    SDL_BroadcastCondition(v->c_vdec);
    SDL_BroadcastCondition(v->c_fill);
    SDL_UnlockMutex(v->mu);
    if (v->demux_t) SDL_WaitThread(v->demux_t, NULL);
    if (v->adec_t) SDL_WaitThread(v->adec_t, NULL);
    if (v->vdec_t) SDL_WaitThread(v->vdec_t, NULL);
    avcodec_free_context(&v->vctx);
    avcodec_free_context(&v->actx);
    q_flush(&v->aq);
    q_flush(&v->vq);
    free(v->aq.e);
    free(v->vq.e);
    for (s32 i = 0; i <= VFQ; i++) {
        Pic *p = i < VFQ ? &v->fq[i] : &v->disp;
        free(p->rgba);
        free(p->luma);
    }
    free(v->ring);
    input_close(&v->in);
    SDL_DestroyCondition(v->c_demux);
    SDL_DestroyCondition(v->c_adec);
    SDL_DestroyCondition(v->c_vdec);
    SDL_DestroyCondition(v->c_fill);
    SDL_DestroyMutex(v->mu);
    free(v);
}

// --- the clock and the pictures (the caller's thread) -----------------------------------------------------

static f64 clock_locked(const Video *v)
{
    if (!v->started || v->paused || v->auto_paused) return v->pos0;
    return v->pos0 + (f64)(v->now - v->t0) * 0.001;
}

static bool primed_locked(const Video *v)
{
    if (v->failed) return true;
    bool p = v->vidx < 0 || v->fq_n > 0 || v->v_eof || v->disp_valid;
    bool a = v->aidx < 0 || v->ring_n >= AU_RATE / 20 || v->a_eof;
    return p && a;
}

// Take the pictures due by the clock; the newest due one is shown.
static void take_locked(Video *v, f64 pos)
{
    s32 took = 0;
    while (v->fq_n > 0) {
        Pic *f = &v->fq[v->fq_r];
        if (f->gen != v->gen) {
            v->fq_r = (v->fq_r + 1) % VFQ;
            v->fq_n--;
            v->st.dropped++;
            SDL_SignalCondition(v->c_vdec);
            continue;
        }
        bool shown = v->disp_valid && v->disp_gen == v->gen;
        if (shown && f->pts > pos + 0.005) break;
        // the picture is ours: its buffers swap with the shown one's (the decoder gets those back)
        Pic t = v->disp;
        v->disp.rgba = f->rgba, v->disp.luma = f->luma, v->disp.pts = f->pts;
        f->rgba = t.rgba, f->luma = t.luma;
        v->disp_valid = true;
        v->disp_gen = v->gen;
        v->fq_r = (v->fq_r + 1) % VFQ;
        v->fq_n--;
        v->serial++;
        took++;
        SDL_SignalCondition(v->c_vdec);
    }
    if (took > 1) v->st.dropped += (u32)(took - 1);
    if (took) v->st.pictures++;
}

void video_tick(Video *v, u64 now_ms)
{
    if (!v) return;
    SDL_LockMutex(v->mu);
    v->now = now_ms;
    if (!v->watched) v->watched = now_ms;
    if ((v->flags & VIDEO_AUTO_PAUSE) && v->started) {
        bool idle = now_ms - v->watched > WATCH_MS;
        if (idle && !v->auto_paused) v->pos0 = clock_locked(v), v->auto_paused = true;
        else if (!idle && v->auto_paused) v->t0 = now_ms, v->auto_paused = false;
    }
    if (!v->started) {
        u64 w0 = SDL_GetTicks();
        while (v->blocking && !primed_locked(v) && !v->abort && SDL_GetTicks() - w0 < BLOCK_WAIT_MS) SDL_WaitConditionTimeout(v->c_fill, v->mu, 50);
        if (primed_locked(v)) {
            v->started = true;
            v->t0 = now_ms;
        }
    }
    if (v->started && v->vidx >= 0) {
        f64 pos = clock_locked(v) - v->picture_delay;
        take_locked(v, pos);
        // offline: wait until this generation has a picture shown and the one after it exists (or the end), so
        // the one shown is the due one
        u64 w0 = SDL_GetTicks();
        while (v->blocking && !v->failed && !v->abort && SDL_GetTicks() - w0 < BLOCK_WAIT_MS) {
            bool shown = v->disp_valid && v->disp_gen == v->gen, next = false;
            for (s32 i = 0; i < v->fq_n; i++)
                if (v->fq[(v->fq_r + i) % VFQ].gen == v->gen && v->fq[(v->fq_r + i) % VFQ].pts > pos + 0.005) next = true;
            if (v->v_eof || (shown && (next || v->fq_n >= VFQ))) break;
            SDL_WaitConditionTimeout(v->c_fill, v->mu, 50);
            take_locked(v, pos);
        }
    }
    SDL_UnlockMutex(v->mu);
}

void video_pause(Video *v, bool paused)
{
    if (!v) return;
    SDL_LockMutex(v->mu);
    if (paused && !v->paused) v->pos0 = clock_locked(v);
    if (!paused && v->paused) v->t0 = v->now;
    v->paused = paused;
    SDL_UnlockMutex(v->mu);
}

void video_seek(Video *v, f64 seconds)
{
    if (!v) return;
    if (seconds < 0) seconds = 0;
    if (v->duration > 0 && seconds > v->duration) seconds = v->duration;
    SDL_LockMutex(v->mu);
    v->seek_req = true;
    v->seek_target = seconds;
    v->gen++;
    v->v_target = v->vidx >= 0 ? seconds : NAN;
    v->a_target = v->aidx >= 0 ? seconds : NAN;
    v->ring_n = 0;   // the audio from before is gone at once
    v->demux_eof = v->a_eof = v->v_eof = false;
    v->fq_r = (v->fq_r + v->fq_n) % VFQ;
    v->fq_n = 0;
    v->pos0 = seconds;
    v->t0 = v->now;
    v->st.seeks++;
    SDL_BroadcastCondition(v->c_demux);
    SDL_BroadcastCondition(v->c_adec);
    SDL_BroadcastCondition(v->c_vdec);
    SDL_UnlockMutex(v->mu);
}

void video_set_loop(Video *v, bool loop)
{
    if (!v) return;
    SDL_LockMutex(v->mu);
    v->loop = loop;
    SDL_UnlockMutex(v->mu);
}

void video_set_gain(Video *v, f32 gain)
{
    if (!v) return;
    SDL_LockMutex(v->mu);
    v->gain = gain >= 0.0F && gain < 16.0F ? gain : 1.0F;
    SDL_UnlockMutex(v->mu);
}

void video_set_blocking(Video *v, bool on)
{
    if (!v) return;
    SDL_LockMutex(v->mu);
    v->blocking = on;
    SDL_BroadcastCondition(v->c_adec);
    SDL_UnlockMutex(v->mu);
}

const u8 *video_picture(Video *v, u32 *w, u32 *h, u32 *serial)
{
    if (!v) return NULL;
    SDL_LockMutex(v->mu);
    v->watched = v->now;
    if (v->auto_paused) v->t0 = v->now, v->auto_paused = false;
    const u8 *p = v->disp_valid ? v->disp.rgba : NULL;
    if (w) *w = v->out_w;
    if (h) *h = v->out_h;
    if (serial) *serial = v->serial;
    SDL_UnlockMutex(v->mu);
    return p;   // (only this thread swaps the shown buffers)
}

const f32 *video_luma(Video *v, u32 *serial)
{
    if (!v || !v->disp_valid || !(v->flags & VIDEO_LUMA)) return NULL;
    if (serial) *serial = v->serial;
    return v->disp.luma;
}

f64 video_position(const Video *v)
{
    if (!v) return 0.0;
    SDL_LockMutex(v->mu);
    f64 p = clock_locked(v);
    SDL_UnlockMutex(v->mu);
    return p;
}

f64 video_duration(const Video *v) { return v ? v->duration : 0.0; }
bool video_has_picture(const Video *v) { return v && v->vidx >= 0; }
bool video_has_audio(const Video *v) { return v && v->aidx >= 0; }

bool video_ended(Video *v)
{
    if (!v) return true;
    SDL_LockMutex(v->mu);
    bool e = !v->loop && v->started && v->demux_eof && !v->seek_req;
    if (e && v->vidx >= 0) e = v->v_eof && v->fq_n == 0 && (!v->disp_valid || clock_locked(v) >= v->disp.pts + v->frame_dur);
    if (e && v->aidx >= 0) e = v->a_eof && v->ring_n == 0;
    SDL_UnlockMutex(v->mu);
    return e;
}

bool video_failed(Video *v)
{
    if (!v) return true;
    SDL_LockMutex(v->mu);
    bool f = v->failed;
    SDL_UnlockMutex(v->mu);
    return f;
}

static u32 audio_read(void *user, s16 *out, u32 frames)
{
    Video *v = user;
    SDL_LockMutex(v->mu);
    u32 got = 0;
    if (v->started && !v->paused && !v->auto_paused && !v->failed) {
        u64 w0 = SDL_GetTicks();
        while (v->blocking && v->ring_n < frames && !v->a_eof && !v->abort && !v->failed && SDL_GetTicks() - w0 < BLOCK_WAIT_MS)
            SDL_WaitConditionTimeout(v->c_fill, v->mu, 50);
        u32 n = v->ring_n < frames ? v->ring_n : frames;
        f32 g = v->gain;
        for (u32 i = 0; i < n; i++) {
            u32 r = (v->ring_r + i) % ARING;
            for (s32 c = 0; c < 2; c++) {
                s32 s = (s32)lrintf((f32)v->ring[2 * r + c] * g);
                out[2 * i + c] = (s16)(s > 32767 ? 32767 : s < -32768 ? -32768 : s);
            }
        }
        v->ring_r = (v->ring_r + n) % ARING;
        v->ring_n -= n;
        v->st.audio_frames += n;
        got = n;
        if (n < frames && !(v->a_eof && v->demux_eof && !v->loop)) v->st.underruns++;
        SDL_SignalCondition(v->c_adec);
    }
    bool ended = v->started && v->a_eof && v->demux_eof && !v->loop && v->ring_n == 0 && !v->seek_req;
    SDL_UnlockMutex(v->mu);
    if (ended) return got;   // the end: fewer frames
    memset(out + 2 * got, 0, (size_t)(frames - got) * 2 * sizeof(s16));
    return frames;
}

AuStream video_audio(Video *v)
{
    AuStream s = { v, AU_RATE, audio_read };
    if (!v || v->aidx < 0) s.read = NULL;
    return s;
}

VideoStats video_stats(Video *v)
{
    VideoStats s;
    memset(&s, 0, sizeof s);
    if (!v) return s;
    SDL_LockMutex(v->mu);
    s = v->st;
    SDL_UnlockMutex(v->mu);
    return s;
}

#else // !SM_VIDEO: a build without libav (CMake -DSM_VIDEO=OFF). Nothing opens; the themes use their fallbacks.

bool video_available(void) { return false; }
const char *video_version(void) { return ""; }
static bool no_video(char *err, size_t n)
{
    if (err && n) snprintf(err, n, "built without video (SM_VIDEO=OFF)");
    return false;
}
Video *video_open(const VideoSource *src, const VideoOpen *o, char *err, size_t errlen)
{
    (void)src, (void)o;
    no_video(err, errlen);
    return NULL;
}
void video_close(Video *v) { (void)v; }
bool video_probe(const VideoSource *src, VideoInfo *out, char *err, size_t errlen)
{
    (void)src;
    memset(out, 0, sizeof *out);
    return no_video(err, errlen);
}
s16 *video_decode_audio(const VideoSource *src, f64 max_seconds, u32 *frames)
{
    (void)src, (void)max_seconds;
    *frames = 0;
    return NULL;
}
void video_tick(Video *v, u64 now_ms) { (void)v, (void)now_ms; }
void video_pause(Video *v, bool paused) { (void)v, (void)paused; }
void video_seek(Video *v, f64 seconds) { (void)v, (void)seconds; }
void video_set_loop(Video *v, bool loop) { (void)v, (void)loop; }
void video_set_gain(Video *v, f32 gain) { (void)v, (void)gain; }
void video_set_blocking(Video *v, bool on) { (void)v, (void)on; }
const u8 *video_picture(Video *v, u32 *w, u32 *h, u32 *serial)
{
    (void)v, (void)w, (void)h, (void)serial;
    return NULL;
}
const f32 *video_luma(Video *v, u32 *serial)
{
    (void)v, (void)serial;
    return NULL;
}
f64 video_position(const Video *v) { (void)v; return 0.0; }
f64 video_duration(const Video *v) { (void)v; return 0.0; }
bool video_has_picture(const Video *v) { (void)v; return false; }
bool video_has_audio(const Video *v) { (void)v; return false; }
bool video_ended(Video *v) { (void)v; return true; }
bool video_failed(Video *v) { (void)v; return true; }
AuStream video_audio(Video *v)
{
    AuStream s = { v, AU_RATE, NULL };
    return s;
}
VideoStats video_stats(Video *v)
{
    VideoStats s;
    (void)v;
    memset(&s, 0, sizeof s);
    return s;
}

#endif
