// asset_codec.c — the wire forms of an asset transfer (assets.h, "codecs").
//
// Decoding is network input: the caller sizes the output from the OFFER (bounded by the receiver's
// max_len), and a stream that would decode to anything but exactly that many bytes, or that has
// bytes left over, is rejected. Nothing here allocates on the decode side.
#include "assets.h"

#include <limits.h>
#include <stdlib.h>

#ifdef SS_HAVE_ZLIB
#include <zlib.h>
#endif
#ifdef SS_HAVE_ZSTD
#include <zstd.h>
#endif

// Measured on the asset streams of the master branch (FRONTEND §3.8 M6): zstd 3 is within a few percent of 9
// for a third of the time; level 19 shrinks Brawl another 30% but costs seconds on the host.
#define ZSTD_STREAM_LEVEL 3
#define DEFLATE_STREAM_LEVEL 6
#define ZSTD_WINDOW_LOG_MAX 27 // the decoder's memory bound (128 MB window; zstd's own default)

u8 asset_codecs(void) {
    u8 m = ASSET_CODEC_BIT(ASSET_CODEC_RAW);
#ifdef SS_HAVE_ZLIB
    m |= ASSET_CODEC_BIT(ASSET_CODEC_DEFLATE);
#endif
#ifdef SS_HAVE_ZSTD
    m |= ASSET_CODEC_BIT(ASSET_CODEC_ZSTD);
#endif
    return m;
}

u8 asset_codec_pick(u8 mask) {
    mask &= asset_codecs();
    if (mask & ASSET_CODEC_BIT(ASSET_CODEC_ZSTD)) return ASSET_CODEC_ZSTD;
    if (mask & ASSET_CODEC_BIT(ASSET_CODEC_DEFLATE)) return ASSET_CODEC_DEFLATE;
    return ASSET_CODEC_RAW;
}

const char *asset_codec_name(u8 codec) {
    switch (codec) {
    case ASSET_CODEC_RAW: return "raw";
    case ASSET_CODEC_DEFLATE: return "deflate";
    case ASSET_CODEC_ZSTD: return "zstd";
    }
    return "unknown";
}

bool asset_encode(u8 codec, s32 level, const u8 *src, size_t n, u8 **out, size_t *outn) {
    *out = NULL;
    *outn = 0;
    if (codec == ASSET_CODEC_RAW) {
        u8 *b = (u8 *)malloc(n ? n : 1);
        if (!b) return false;
        if (n) memcpy(b, src, n);
        *out = b;
        *outn = n;
        return true;
    }
#ifdef SS_HAVE_ZLIB
    if (codec == ASSET_CODEC_DEFLATE) {
        if (n > (size_t)UINT_MAX / 2) return false;
        uLongf cap = compressBound((uLong)n);
        u8 *b = (u8 *)malloc(cap ? cap : 1);
        if (!b) return false;
        if (compress2(b, &cap, src, (uLong)n, level ? level : DEFLATE_STREAM_LEVEL) != Z_OK) {
            free(b);
            return false;
        }
        *out = b;
        *outn = (size_t)cap;
        return true;
    }
#endif
#ifdef SS_HAVE_ZSTD
    if (codec == ASSET_CODEC_ZSTD) {
        size_t cap = ZSTD_compressBound(n);
        u8 *b = (u8 *)malloc(cap ? cap : 1);
        if (!b) return false;
        // The frame header carries the content size (decode checks it) and a content checksum, so
        // a damaged frame fails here as deflate's adler32 does, before the blob's own hash.
        ZSTD_CCtx *c = ZSTD_createCCtx();
        size_t r = c ? 0 : (size_t)-1;
        if (c) {
            ZSTD_CCtx_setParameter(c, ZSTD_c_compressionLevel, level ? level : ZSTD_STREAM_LEVEL);
            ZSTD_CCtx_setParameter(c, ZSTD_c_checksumFlag, 1);
            ZSTD_CCtx_setParameter(c, ZSTD_c_contentSizeFlag, 1);
            r = ZSTD_compress2(c, b, cap, src, n);
            ZSTD_freeCCtx(c);
        }
        if (!c || ZSTD_isError(r)) {
            free(b);
            return false;
        }
        *out = b;
        *outn = r;
        return true;
    }
#endif
    (void)level;
    return false;
}

bool asset_decode(u8 codec, const u8 *src, size_t n, u8 *dst, size_t dstn) {
    if (codec == ASSET_CODEC_RAW) {
        if (n != dstn) return false;
        if (n) memcpy(dst, src, n);
        return true;
    }
#ifdef SS_HAVE_ZLIB
    if (codec == ASSET_CODEC_DEFLATE) {
        if (n > UINT_MAX || dstn > UINT_MAX) return false;
        z_stream z;
        memset(&z, 0, sizeof(z));
        if (inflateInit(&z) != Z_OK) return false;
        z.next_in = (Bytef *)(uintptr_t)src;
        z.avail_in = (uInt)n;
        z.next_out = dst;
        z.avail_out = (uInt)dstn;
        int r = inflate(&z, Z_FINISH);
        // Z_STREAM_END with every input byte used and the output exactly full; anything else
        // (Z_BUF_ERROR: it wanted more room or more input; a data error) is a reject.
        bool ok = r == Z_STREAM_END && z.avail_in == 0 && z.total_out == dstn;
        inflateEnd(&z);
        return ok;
    }
#endif
#ifdef SS_HAVE_ZSTD
    if (codec == ASSET_CODEC_ZSTD) {
        // One frame, exactly n bytes of it, declaring exactly dstn bytes of content.
        if (ZSTD_findFrameCompressedSize(src, n) != n) return false;
        unsigned long long cs = ZSTD_getFrameContentSize(src, n);
        if (cs == ZSTD_CONTENTSIZE_UNKNOWN || cs == ZSTD_CONTENTSIZE_ERROR || cs != (unsigned long long)dstn) return false;
        ZSTD_DCtx *d = ZSTD_createDCtx();
        if (!d) return false;
        ZSTD_DCtx_setParameter(d, ZSTD_d_windowLogMax, ZSTD_WINDOW_LOG_MAX);
        size_t r = ZSTD_decompressDCtx(d, dst, dstn, src, n);
        ZSTD_freeDCtx(d);
        return !ZSTD_isError(r) && r == dstn;
    }
#endif
    return false;
}
