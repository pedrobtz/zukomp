/* LZ4, as two codecs: `lz4-frame` (the LZ4 frame format, magic
 * 04 22 4D 18) and `lz4-block` (one bare LZ4 block, no header at all).
 *
 * They are distinct identities for the reason gzip and deflate-raw are
 * (design 3): different bytes on the wire, and only one of them is
 * detectable.
 *
 * Levels follow liblz4's frame API, for both codecs: 1 (the default) is the
 * fast compressor, 2..12 the HC compressor (LZ4HC_CLEVEL_MIN is 2), and a
 * negative level -N is the fast compressor at acceleration N + 1 -- the
 * inverted axis design 4 warns about, which is why "fast" and "best" are
 * declared below rather than read off the range. Level 0 behaves as 1, as
 * in liblz4.
 *
 * lz4-frame streams in both directions through LZ4F_*. The decoder is fed
 * whatever windows the driver offers, as liblz4 allows. The encoder cannot
 * be: LZ4F_compressUpdate() requires room for its worst case in one go, so
 * it writes into a staging buffer that is then drained into the caller's
 * window, a byte at a time if need be.
 *
 * lz4-block cannot stream at all: a block has no length and no end marker,
 * so neither direction can start before it has the whole input. Both buffer
 * the input until ZU_FINISH and then work in one pass, directly in the
 * caller's window when it is large enough -- the one-shot case -- and
 * through a staging buffer otherwise. */
#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include "lz4.h"
#include "lz4hc.h"
#define LZ4F_STATIC_LINKING_ONLY   /* LZ4F_getErrorCode() */
#include "lz4frame.h"
#include "zu_internal.h"

/* -- lz4-block size ceilings (zu_internal.h, #77) ------------------------- */

#ifdef ZU_INT_ARCHIVE
/* libzukomp.a has no test seam: it holds no writable global (#173), and
   the ceilings are lowered only from zukomp_test.c, which it omits. */
#define zu_int_lz4b_test_encode_in ((size_t) 0)
#define zu_int_lz4b_test_decode_in ((size_t) 0)
#else
static size_t zu_int_lz4b_test_encode_in = 0;
static size_t zu_int_lz4b_test_decode_in = 0;
#endif

/* The largest input the block compressor takes. */
size_t zu_int_lz4b_encode_in_max(void)
{
    return zu_int_lz4b_test_encode_in != 0 ? zu_int_lz4b_test_encode_in
                                           : (size_t) LZ4_MAX_INPUT_SIZE;
}

/* The largest compressed block the decoder takes: what liblz4's int
   compressedSize can carry. Every block the compressor can produce fits,
   LZ4_COMPRESSBOUND(LZ4_MAX_INPUT_SIZE) being 2,122,219,150. */
size_t zu_int_lz4b_decode_in_max(void)
{
    return zu_int_lz4b_test_decode_in != 0 ? zu_int_lz4b_test_decode_in
                                           : (size_t) INT_MAX;
}

/* A test may only lower a ceiling: every int narrowing below relies on the
   real ones. `previous` receives the overrides being replaced. */
#ifndef ZU_INT_ARCHIVE
void zu_int_lz4b_set_test_ceilings(size_t encode_in, size_t decode_in,
                                   size_t previous[2])
{
    previous[0] = zu_int_lz4b_test_encode_in;
    previous[1] = zu_int_lz4b_test_decode_in;
    zu_int_lz4b_test_encode_in =
        (encode_in <= (size_t) LZ4_MAX_INPUT_SIZE) ? encode_in : 0;
    zu_int_lz4b_test_decode_in =
        (decode_in <= (size_t) INT_MAX) ? decode_in : 0;
}
#endif

/* Input handed to LZ4F_compressUpdate() per call, and so what the staging
   buffer is sized for. One default (64 KiB) block. */
#define ZU_INT_LZ4F_CHUNK ((size_t) 64 * 1024)

/* The level range both codecs accept. The bottom is the level at which
   liblz4's acceleration (-level + 1) reaches LZ4_ACCELERATION_MAX, 65537;
   anything lower would behave identically. The top is LZ4HC_CLEVEL_MAX. */
#define ZU_INT_LZ4_LEVEL_MIN     (-65536)
#define ZU_INT_LZ4_LEVEL_MAX     LZ4HC_CLEVEL_MAX
#define ZU_INT_LZ4_LEVEL_DEFAULT 1

static const uint8_t zu_int_lz4_no_input[1] = { 0 };
/* const, so that libzukomp.a holds no writable global (#173). It is handed
   over only with a capacity of 0, so nothing is ever written through it. */
static const uint8_t zu_int_lz4_no_output[1] = { 0 };
#define ZU_INT_LZ4_NO_OUTPUT ((uint8_t *) zu_int_lz4_no_output)

typedef struct {
    int           encoder;
    int32_t       level;

    /* lz4-frame */
    LZ4F_cctx    *cctx;
    LZ4F_dctx    *dctx;
    LZ4F_preferences_t prefs;
    int           started;     /* encoder: frame header produced */
    int           ended;       /* encoder: frame end mark produced */
    zu_int_frames frames;      /* decoder: frame continuation */
    uint8_t       head[5];      /* decoder: this frame's first bytes, up to
                                   and including FLG, as fed to liblz4 */
    size_t        head_n;       /* header bytes fed so far, all of them */

    /* Staging: bytes produced but not yet delivered. lz4-frame's encoder
       and both lz4-block directions use it. */
    uint8_t      *stage;
    size_t        stage_cap;
    size_t        stage_len;
    size_t        stage_pos;

    /* lz4-block: input gathered until ZU_FINISH */
    uint8_t      *in;
    size_t        in_cap;
    size_t        in_len;
    int           done;
    uint64_t      max_output;  /* decoder */
    int           has_expected;
    uint64_t      expected;
} lz4_state;

static void lz4_free(void *st)
{
    lz4_state *s = st;
    if (s == NULL) {
        return;
    }
    if (s->cctx != NULL) { LZ4F_freeCompressionContext(s->cctx); }
    if (s->dctx != NULL) { LZ4F_freeDecompressionContext(s->dctx); }
    free(s->stage);
    free(s->in);
    free(s);
}

static int zu_int_lz4_level(int32_t level)
{
    return (level == ZU_LEVEL_DEFAULT) ? ZU_INT_LZ4_LEVEL_DEFAULT : (int) level;
}

/* Moves staged bytes into the caller's window. Returns non-zero once the
   stage is empty. */
static int zu_int_lz4_drain(lz4_state *s, zu_buffer *buf)
{
    size_t pending = s->stage_len - s->stage_pos;
    size_t room    = buf->dst_size - buf->dst_pos;
    size_t n       = (pending < room) ? pending : room;
    if (n > 0) {
        memcpy(buf->dst + buf->dst_pos, s->stage + s->stage_pos, n);
        buf->dst_pos  += n;
        s->stage_pos  += n;
    }
    if (s->stage_pos == s->stage_len) {
        s->stage_pos = s->stage_len = 0;
        return 1;
    }
    return 0;
}

/* -- lz4-frame: status mapping ------------------------------------------- */

static zu_status zu_int_lz4f_error(const lz4_state *s, size_t r)
{
    switch (LZ4F_getErrorCode(r)) {
    case LZ4F_ERROR_allocation_failed:
        return ZU_ERR_MEMORY;
    case LZ4F_ERROR_blockChecksum_invalid:
    case LZ4F_ERROR_headerChecksum_invalid:
    case LZ4F_ERROR_contentChecksum_invalid:
        return ZU_ERR_CHECKSUM;
    case LZ4F_ERROR_frameHeader_incomplete:
        return ZU_ERR_TRUNCATED;
    case LZ4F_ERROR_srcSize_tooLarge:
    case LZ4F_ERROR_parameter_invalid:
    case LZ4F_ERROR_compressionLevel_invalid:
        return s->encoder ? ZU_ERR_INVALID_ARGUMENT : ZU_ERR_INVALID_DATA;
    default:
        /* frameType_unknown, headerVersion_wrong, reservedFlag_set,
           maxBlockSize_invalid, decompressionFailed, frameSize_wrong (a
           content size that disagrees with the decoded bytes), ... */
        return s->encoder ? ZU_ERR_INTERNAL : ZU_ERR_INVALID_DATA;
    }
}

/* -- lz4-frame: encoder -------------------------------------------------- */

static void zu_int_lz4f_prefs(lz4_state *s)
{
    memset(&s->prefs, 0, sizeof(s->prefs));
    s->prefs.compressionLevel = zu_int_lz4_level(s->level);
    /* A content checksum (XXH32 of the decoded bytes) in every frame, as
       the lz4 command-line tool writes by default: the end-to-end check
       design 17 requires be verified wherever the format has one. */
    s->prefs.frameInfo.contentChecksumFlag = LZ4F_contentChecksumEnabled;
}

static zu_status lz4f_encoder_new(void **out, const zu_encoder_opts *o)
{
    if (out == NULL || o == NULL) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    lz4_state *s = calloc(1, sizeof(*s));
    if (s == NULL) {
        return ZU_ERR_MEMORY;
    }
    s->encoder = 1;
    s->level   = o->level;
    zu_int_lz4f_prefs(s);
    if (LZ4F_isError(LZ4F_createCompressionContext(&s->cctx, LZ4F_VERSION))) {
        lz4_free(s);
        return ZU_ERR_MEMORY;
    }
    /* Covers LZ4F_compressUpdate() of one chunk with a block already
       buffered, LZ4F_flush() and LZ4F_compressEnd() -- the bound accounts
       for all three -- and the frame header, which is at most 19 bytes. */
    size_t cap = LZ4F_compressBound(ZU_INT_LZ4F_CHUNK, &s->prefs);
    if (cap < LZ4F_HEADER_SIZE_MAX) {
        cap = LZ4F_HEADER_SIZE_MAX;
    }
    s->stage = malloc(cap);
    if (s->stage == NULL) {
        lz4_free(s);
        return ZU_ERR_MEMORY;
    }
    s->stage_cap = cap;
    *out = s;
    return ZU_OK;
}

static zu_status lz4f_encoder_reset(void *st, const zu_encoder_opts *o)
{
    lz4_state *s = st;
    if (s == NULL || s->cctx == NULL) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    if (o != NULL && o->level != ZU_LEVEL_DEFAULT) {
        s->level = o->level;
    }
    /* LZ4F_compressBegin() starts a fresh frame on the same context, so a
       reset is a matter of forgetting where the last one got to. The bound
       the stage was sized from does not depend on the level. */
    zu_int_lz4f_prefs(s);
    s->started = s->ended = s->done = 0;
    s->stage_len = s->stage_pos = 0;
    return ZU_OK;
}

static zu_status lz4f_encoder_process(void *st, zu_buffer *buf, zu_flush flush)
{
    lz4_state *s = st;
    if (s == NULL || buf == NULL) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    int flushed = 0;
    for (;;) {
        if (!zu_int_lz4_drain(s, buf)) {
            return ZU_NEED_OUTPUT;
        }
        if (s->done) {
            return ZU_STREAM_END;
        }
        if (s->ended) {
            s->done = 1;          /* end mark delivered */
            return ZU_STREAM_END;
        }

        size_t avail_in = buf->src_size - buf->src_pos;
        size_t r;
        if (!s->started) {
            if (flush == ZU_FINISH) {
                /* The whole input is in this call, so the frame can say how
                   long it is. Same rule as zstd's pledged size. */
                s->prefs.frameInfo.contentSize = (unsigned long long) avail_in;
            }
            r = LZ4F_compressBegin(s->cctx, s->stage, s->stage_cap, &s->prefs);
            s->started = 1;
        } else if (avail_in > 0) {
            size_t take = (avail_in < ZU_INT_LZ4F_CHUNK) ? avail_in
                                                         : ZU_INT_LZ4F_CHUNK;
            r = LZ4F_compressUpdate(s->cctx, s->stage, s->stage_cap,
                                    buf->src + buf->src_pos, take, NULL);
            if (!LZ4F_isError(r)) {
                buf->src_pos += take;   /* liblz4 takes all of it */
            }
        } else if (flush == ZU_FINISH) {
            r = LZ4F_compressEnd(s->cctx, s->stage, s->stage_cap, NULL);
            if (!LZ4F_isError(r)) {
                s->ended = 1;
            }
        } else if (flush == ZU_FLUSH && !flushed) {
            r = LZ4F_flush(s->cctx, s->stage, s->stage_cap, NULL);
            flushed = 1;
        } else {
            return ZU_NEED_INPUT;
        }
        if (LZ4F_isError(r)) {
            return zu_int_lz4f_error(s, r);
        }
        s->stage_len = r;
        s->stage_pos = 0;
    }
}

/* -- lz4-frame: decoder -------------------------------------------------- */

static zu_status lz4f_decoder_new(void **out, const zu_decoder_opts *o)
{
    if (out == NULL || o == NULL) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    lz4_state *s = calloc(1, sizeof(*s));
    if (s == NULL) {
        return ZU_ERR_MEMORY;
    }
    if (LZ4F_isError(LZ4F_createDecompressionContext(&s->dctx, LZ4F_VERSION))) {
        lz4_free(s);
        return ZU_ERR_MEMORY;
    }
    zu_int_frames_init(&s->frames, ZU_INT_FRAMES_LZ4, o->flags);
    *out = s;
    return ZU_OK;
}

static zu_status lz4f_decoder_reset(void *st, const zu_decoder_opts *o)
{
    lz4_state *s = st;
    if (s == NULL || s->dctx == NULL) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    LZ4F_resetDecompressionContext(s->dctx);
    s->head_n = 0;
    zu_int_frames_init(&s->frames, ZU_INT_FRAMES_LZ4,
                       (o != NULL) ? o->flags : s->frames.flags);
    return ZU_OK;
}

/* The frame-header record, for the dictionary rule. A frame that names a
   dictionary needs one this build does not have, so it is
   ZU_ERR_UNSUPPORTED, as zstd's dictionary_wrong is and zlib's FDICT is
   (design 7). liblz4 does not refuse it: it decodes without the dictionary
   until a block reaches back into it, which came out as invalid data, or for
   a frame that never does, as success.
 *
   Read here rather than through LZ4F_getFrameInfo(), which, once a header
   is decoded, calls LZ4F_decompress() with NULL buffers -- pointer
   arithmetic UBSan rejects. The header is fed one byte a call and the rule
   applied only once liblz4 has taken the header's last byte, which is when
   it validates version, reserved bits, BD and the header checksum: those
   errors come first, so a frame with the dictionary bit and a reserved bit
   set is invalid data, like any other with a reserved bit set. */

/* How many header bytes this frame has, once FLG has been seen; until
   then, or for a frame that is not an LZ4 frame (a skippable one), the
   five bytes up to FLG. */
static size_t zu_int_lz4f_header_len(const lz4_state *s)
{
    static const uint8_t magic[4] = { 0x04, 0x22, 0x4D, 0x18 };
    if (s->head_n < sizeof(s->head) || memcmp(s->head, magic, 4) != 0) {
        return sizeof(s->head);
    }
    const uint8_t flg = s->head[4];
    return 7u + ((flg & 0x08) ? 8u : 0u) + ((flg & 0x01) ? 4u : 0u);
}

/* Records n header bytes fed to liblz4, which took them without error.
   Non-zero when that completed the header of a frame that names a
   dictionary. */
static int zu_int_lz4f_note(lz4_state *s, const uint8_t *p, size_t n)
{
    static const uint8_t magic[4] = { 0x04, 0x22, 0x4D, 0x18 };
    const size_t before = s->head_n;
    for (size_t i = 0; i < n; i++) {
        if (s->head_n < sizeof(s->head)) {
            s->head[s->head_n] = p[i];
        }
        s->head_n++;
    }
    const size_t len = zu_int_lz4f_header_len(s);
    return before < len && s->head_n >= len &&
           memcmp(s->head, magic, 4) == 0 && (s->head[4] & 0x01) != 0;
}

static zu_status lz4f_feed_held(void *st, const uint8_t *p, size_t n)
{
    lz4_state *s = st;
    size_t dsize = 0, ssize = n;
    size_t r = LZ4F_decompress(s->dctx, ZU_INT_LZ4_NO_OUTPUT, &dsize,
                               p, &ssize, NULL);
    if (LZ4F_isError(r)) {
        return zu_int_lz4f_error(s, r);
    }
    if (zu_int_lz4f_note(s, p, ssize)) {
        return ZU_ERR_UNSUPPORTED;
    }
    return (ssize == n && dsize == 0) ? ZU_OK : ZU_ERR_INTERNAL;
}

/* zu_int_frames_stalled()'s probe: one byte of output room, no input. */
static zu_status lz4f_probe(void *st, uint8_t *one, size_t *written,
                            int *frame_end)
{
    lz4_state *s = st;
    size_t dsize = 1, ssize = 0;
    size_t r = LZ4F_decompress(s->dctx, one, &dsize, zu_int_lz4_no_input,
                               &ssize, NULL);
    if (LZ4F_isError(r)) {
        return zu_int_lz4f_error(s, r);
    }
    *written   = dsize;
    *frame_end = (r == 0);
    return ZU_OK;
}

static zu_status lz4f_decoder_process(void *st, zu_buffer *buf, zu_flush flush)
{
    lz4_state *s = st;
    if (s == NULL || buf == NULL) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    for (;;) {
        if (!zu_int_frames_pay(&s->frames, buf)) {
            return ZU_NEED_OUTPUT;
        }
        if (s->frames.state != ZU_INT_FRAME_BODY) {
            /* Between frames, however the last one ended -- here or in the
               stall probe -- so the next frame's first bytes are its own.
               Those of the frame that just ended say whether it was a
               skippable one (magic 0x184D2A5?, #137); head_n is non-zero
               only on the first pass after a frame ends. */
            if (s->head_n >= 4) {
                s->frames.skippable = (s->head[0] & 0xF0) == 0x50 &&
                                      s->head[1] == 0x2A &&
                                      s->head[2] == 0x4D &&
                                      s->head[3] == 0x18;
            }
            s->head_n = 0;
            zu_status fs = zu_int_frames_between(&s->frames, buf, flush,
                                                 lz4f_feed_held, s);
            if (fs != ZU_OK) {
                return fs;
            }
            continue;
        }

        const size_t avail_in  = buf->src_size - buf->src_pos;
        const size_t avail_out = buf->dst_size - buf->dst_pos;
        size_t ssize = avail_in, dsize = avail_out;
        /* Until this frame's header has been taken, one byte a call, so
           the dictionary rule (zu_int_lz4f_note()) is applied right after
           liblz4 validates the header and before it can reach the frame's
           end: given more, one call can read a whole small frame. At most
           19 bytes a frame. */
        if (s->head_n < zu_int_lz4f_header_len(s) && ssize > 1) {
            ssize = 1;
        }
        const size_t in_at = buf->src_pos;
        /* Never NULL, even for an empty window: liblz4 computes
           `dst + size` and `src + size` unguarded. */
        size_t r = LZ4F_decompress(
            s->dctx,
            (buf->dst == NULL) ? ZU_INT_LZ4_NO_OUTPUT : buf->dst + buf->dst_pos,
            &dsize,
            (buf->src == NULL) ? zu_int_lz4_no_input : buf->src + buf->src_pos,
            &ssize, NULL);
        if (LZ4F_isError(r)) {
            /* LZ4's legacy frame (magic 0x184C2102, what `lz4 -l` writes)
               is well-formed and has no decoder in liblz4's frame API, so
               it is unsupported, not invalid data (design 7, #138).
               liblz4 reads the magic only once it has seven header bytes,
               by which time head holds the first five. */
            static const uint8_t legacy[4] = { 0x02, 0x21, 0x4C, 0x18 };
            if (s->head_n >= 4 && memcmp(s->head, legacy, 4) == 0) {
                return ZU_ERR_UNSUPPORTED;
            }
            return zu_int_lz4f_error(s, r);
        }
        buf->src_pos += ssize;
        buf->dst_pos += dsize;

        if (s->head_n < zu_int_lz4f_header_len(s) && buf->src != NULL &&
            zu_int_lz4f_note(s, buf->src + in_at, ssize)) {
            return ZU_ERR_UNSUPPORTED;
        }

        if (r == 0) {
            /* Frame complete, checksums verified, everything flushed; the
               context is ready for another frame. */
            zu_int_frames_ended(&s->frames);
            continue;   /* head_n is reset, and read first, between frames */
        }
        if (ssize == 0 && dsize == 0) {
            zu_status ss = zu_int_frames_stalled(&s->frames, avail_in,
                                                 avail_out, flush,
                                                 lz4f_probe, s);
            if (ss != ZU_OK) {
                return ss;
            }
        }
    }
}

static zu_status lz4f_bound(int32_t level, size_t n, size_t *out)
{
    if (out == NULL) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    /* LZ4F_compressFrameBound() counts the frame's blocks in an unsigned
       (LZ4F_compressBound_internal() in lz4frame.c), so past UINT_MAX
       blocks it wraps and returns a tiny "bound": 27 bytes for 2^48 (#85).
       Refuse those sizes rather than promise a buffer that cannot hold the
       output. The block size is the default, LZ4F_max64KB, which the
       encoder also uses; the - 1 leaves room for the partial block. */
    if (n / ((size_t) 64 * 1024) >= (size_t) UINT_MAX - 1) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    LZ4F_preferences_t prefs;
    memset(&prefs, 0, sizeof(prefs));
    prefs.compressionLevel = zu_int_lz4_level(level);
    prefs.frameInfo.contentChecksumFlag = LZ4F_contentChecksumEnabled;
    /* With the content size declared, which only lengthens the header and
       so only makes this a safer upper bound for a frame without one. */
    prefs.frameInfo.contentSize = (unsigned long long) n;
    size_t b = LZ4F_compressFrameBound(n, &prefs);
    if (LZ4F_isError(b)) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    *out = b;
    return ZU_OK;
}

/* -- lz4-block ------------------------------------------------------------ */

static zu_status lz4b_new(void **out, int encoder, int32_t level,
                          const zu_decoder_opts *d)
{
    if (out == NULL) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    lz4_state *s = calloc(1, sizeof(*s));
    if (s == NULL) {
        return ZU_ERR_MEMORY;
    }
    s->encoder = encoder;
    s->level   = level;
    if (d != NULL) {
        s->max_output   = d->max_output;
        s->has_expected = (d->flags & ZU_DEC_EXPECTED_SIZE) != 0;
        s->expected     = d->expected_size;
    }
    *out = s;
    return ZU_OK;
}

static zu_status lz4b_encoder_new(void **out, const zu_encoder_opts *o)
{
    if (o == NULL) { return ZU_ERR_INVALID_ARGUMENT; }
    return lz4b_new(out, 1, o->level, NULL);
}

static zu_status lz4b_decoder_new(void **out, const zu_decoder_opts *o)
{
    if (o == NULL) { return ZU_ERR_INVALID_ARGUMENT; }
    return lz4b_new(out, 0, ZU_LEVEL_DEFAULT, o);
}

static void zu_int_lz4b_clear(lz4_state *s)
{
    s->in_len    = 0;
    s->stage_len = s->stage_pos = 0;
    s->done      = 0;
}

static zu_status lz4b_encoder_reset(void *st, const zu_encoder_opts *o)
{
    lz4_state *s = st;
    if (s == NULL) { return ZU_ERR_INVALID_ARGUMENT; }
    if (o != NULL && o->level != ZU_LEVEL_DEFAULT) { s->level = o->level; }
    zu_int_lz4b_clear(s);
    return ZU_OK;
}

static zu_status lz4b_decoder_reset(void *st, const zu_decoder_opts *o)
{
    lz4_state *s = st;
    if (s == NULL) { return ZU_ERR_INVALID_ARGUMENT; }
    if (o != NULL) {
        s->max_output   = o->max_output;
        s->has_expected = (o->flags & ZU_DEC_EXPECTED_SIZE) != 0;
        s->expected     = o->expected_size;
    }
    zu_int_lz4b_clear(s);
    return ZU_OK;
}

/* Appends what the caller offered to the gathered input. */
static zu_status zu_int_lz4b_gather(lz4_state *s, zu_buffer *buf)
{
    size_t avail = buf->src_size - buf->src_pos;
    if (avail == 0) {
        return ZU_OK;
    }
    size_t need;
    zu_status st = zu_int_add(s->in_len, avail, &need);
    if (st != ZU_OK) { return st; }
    if (s->encoder ? need > zu_int_lz4b_encode_in_max()
                   : need > zu_int_lz4b_decode_in_max()) {
        /* Past the largest input liblz4 takes in this direction. The
           compressor's ceiling bounds uncompressed bytes and must not be
           applied to a compressed block, which can be larger (#77). A
           block past int is one liblz4 cannot be handed at all: unsupported,
           like a zstd window past libzstd's own ceiling. */
        return s->encoder ? ZU_ERR_INVALID_ARGUMENT : ZU_ERR_UNSUPPORTED;
    }
    if (need > s->in_cap) {
        size_t next;
        st = zu_int_grow(s->in_cap, need - s->in_cap, &next);
        if (st != ZU_OK) { return st; }
        uint8_t *bigger = realloc(s->in, next);
        if (bigger == NULL) { return ZU_ERR_MEMORY; }
        s->in = bigger;
        s->in_cap = next;
    }
    memcpy(s->in + s->in_len, buf->src + buf->src_pos, avail);
    s->in_len    += avail;
    buf->src_pos += avail;
    return ZU_OK;
}

static int zu_int_lz4b_compress(const lz4_state *s, const uint8_t *src,
                                int n, uint8_t *dst, int cap)
{
    int lv = zu_int_lz4_level(s->level);
    if (lv >= LZ4HC_CLEVEL_MIN) {
        return LZ4_compress_HC((const char *) src, (char *) dst, n, cap, lv);
    }
    int accel = (lv < 0) ? -lv + 1 : 1;
    return LZ4_compress_fast((const char *) src, (char *) dst, n, cap, accel);
}

static zu_status zu_int_lz4b_stage(lz4_state *s, size_t n)
{
    if (n > s->stage_cap) {
        uint8_t *p = realloc(s->stage, (n == 0) ? 1 : n);
        if (p == NULL) { return ZU_ERR_MEMORY; }
        s->stage = p;
        s->stage_cap = n;
    }
    return ZU_OK;
}

static zu_status lz4b_encoder_process(void *st, zu_buffer *buf, zu_flush flush)
{
    lz4_state *s = st;
    if (s == NULL || buf == NULL) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    if (s->done) {
        return zu_int_lz4_drain(s, buf) ? ZU_STREAM_END : ZU_NEED_OUTPUT;
    }
    if (flush != ZU_FINISH) {
        /* ZU_FLUSH never gets here: the codec does not advertise it. */
        zu_status gs = zu_int_lz4b_gather(s, buf);
        return (gs != ZU_OK) ? gs : ZU_NEED_INPUT;
    }

    const size_t avail_in  = buf->src_size - buf->src_pos;
    const size_t avail_out = buf->dst_size - buf->dst_pos;

    /* One-shot: nothing gathered and the caller's window fits the worst
       case, so compress straight from their input into their output. */
    if (s->in_len == 0 && avail_in <= zu_int_lz4b_encode_in_max()) {
        int bound = LZ4_compressBound((int) avail_in);
        if (bound > 0 && avail_out >= (size_t) bound) {
            const uint8_t *src = (avail_in == 0 || buf->src == NULL)
                               ? zu_int_lz4_no_input : buf->src + buf->src_pos;
            int w = zu_int_lz4b_compress(s, src, (int) avail_in,
                                         buf->dst + buf->dst_pos, bound);
            if (w <= 0) {
                return ZU_ERR_INTERNAL;
            }
            buf->src_pos += avail_in;
            buf->dst_pos += (size_t) w;
            s->done = 1;
            return ZU_STREAM_END;
        }
    }

    zu_status gs = zu_int_lz4b_gather(s, buf);
    if (gs != ZU_OK) {
        return gs;
    }
    int bound = LZ4_compressBound((int) s->in_len);
    if (bound <= 0) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    gs = zu_int_lz4b_stage(s, (size_t) bound);
    if (gs != ZU_OK) {
        return gs;
    }
    const uint8_t *src = (s->in_len == 0) ? zu_int_lz4_no_input : s->in;
    int w = zu_int_lz4b_compress(s, src, (int) s->in_len, s->stage, bound);
    if (w <= 0) {
        return ZU_ERR_INTERNAL;
    }
    s->stage_len = (size_t) w;
    s->stage_pos = 0;
    s->done = 1;
    free(s->in);              /* the input is no longer needed */
    s->in = NULL;
    s->in_cap = s->in_len = 0;
    return zu_int_lz4_drain(s, buf) ? ZU_STREAM_END : ZU_NEED_OUTPUT;
}

/* The decoder's search for the size of a block nobody told it the size of.
 *
 * LZ4_decompress_safe() succeeds only when the output capacity is at least
 * the block's decoded size, and reports failure the same way whether the
 * capacity was short or the block corrupt. So: try a capacity, and when it
 * fails ask LZ4_decompress_safe_partial() -- which stops at its target and
 * validates only what it decoded -- whether the block is well-formed at
 * least that far. If not, or if it ended short of the capacity, the block
 * is corrupt and the search stops there, at a small allocation. If it
 * filled the capacity, there is more: grow 4x and try again, up to a
 * ceiling of max_output, and never more than what the format can produce
 * from n bytes (one input byte yields at most 255 output bytes). A valid
 * block therefore costs a few passes and memory up to its own size; a
 * caller who knows the size passes ZU_DEC_EXPECTED_SIZE and pays for
 * exactly one. */
static zu_status zu_int_lz4b_search(lz4_state *s, size_t *out_len)
{
    const size_t n = s->in_len;
    size_t ceiling;
    if (zu_int_mul(n, 255, &ceiling) != ZU_OK ||
        zu_int_add(ceiling, 64, &ceiling) != ZU_OK ||
        ceiling > (size_t) INT_MAX) {
        ceiling = (size_t) INT_MAX;
    }
    int limited = 0;   /* is max_output what stops the search? */
    if (s->max_output != 0 && s->max_output < (uint64_t) ceiling) {
        ceiling = (size_t) s->max_output;
        limited = 1;
    }

    /* n <= LZ4_MAX_INPUT_SIZE (~2^31), so n * 4 overflows a 32-bit size_t:
       checked, and saturating to the ceiling it is clamped to anyway. */
    size_t cap;
    if (zu_int_mul(n, 4, &cap) != ZU_OK) { cap = ceiling; }
    if (cap < 4096) { cap = 4096; }
    if (cap > ceiling) { cap = ceiling; }

    for (;;) {
        zu_status st = zu_int_lz4b_stage(s, cap);
        if (st != ZU_OK) { return st; }
        char *dst = (cap == 0) ? (char *) ZU_INT_LZ4_NO_OUTPUT
                               : (char *) s->stage;
        int r = LZ4_decompress_safe((const char *) s->in, dst, (int) n,
                                    (int) cap);
        if (r >= 0) {
            /* liblz4 checks the block format's end-of-block rules (the
               last 5 bytes are literals, the last match starts 12 bytes
               before the end) against the end of the *buffer*. So a block
               that breaks them decodes in a buffer larger than its size,
               and the search's first one always is. Decoding again at
               exactly the size gives the verdict the format defines, the
               one the ZU_DEC_EXPECTED_SIZE path gives, whatever max_output
               is (#93). */
            if ((size_t) r < cap &&
                LZ4_decompress_safe((const char *) s->in, dst, (int) n, r) != r) {
                return ZU_ERR_INVALID_DATA;
            }
            *out_len = (size_t) r;
            return ZU_OK;
        }
        int p = LZ4_decompress_safe_partial((const char *) s->in, dst,
                                            (int) n, (int) cap, (int) cap);
        if (p < 0 || (size_t) p < cap) {
            return ZU_ERR_INVALID_DATA;   /* corrupt within the first cap */
        }
        if (cap >= ceiling) {
            /* Well-formed as far as the ceiling and still going. Under
               max_output that is the limit refusing the block -- unless the
               block ends within the ceiling and only broke the end-of-block
               rules, which the partial decode does not check. liblz4
               accepts such a block given at most MFLIMIT (12) spare bytes,
               so a decode with a little room past the ceiling tells the
               two apart (#93). */
            if (limited && ceiling <= (size_t) INT_MAX - 64) {
                st = zu_int_lz4b_stage(s, ceiling + 64);
                if (st != ZU_OK) { return st; }
                int w = LZ4_decompress_safe((const char *) s->in,
                                            (char *) s->stage, (int) n,
                                            (int) (ceiling + 64));
                if (w >= 0 && (size_t) w <= ceiling) {
                    return ZU_ERR_INVALID_DATA;
                }
            }
            return limited ? ZU_ERR_OUTPUT_LIMIT : ZU_ERR_INVALID_DATA;
        }
        cap = (cap > ceiling / 4) ? ceiling : cap * 4;
    }
}

static zu_status lz4b_decoder_process(void *st, zu_buffer *buf, zu_flush flush)
{
    lz4_state *s = st;
    if (s == NULL || buf == NULL) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    if (s->done) {
        return zu_int_lz4_drain(s, buf) ? ZU_STREAM_END : ZU_NEED_OUTPUT;
    }
    if (flush != ZU_FINISH) {
        zu_status gs = zu_int_lz4b_gather(s, buf);
        return (gs != ZU_OK) ? gs : ZU_NEED_INPUT;
    }

    if (s->has_expected) {
        /* Refuse before allocating: the size is the caller's, but it must
           still fit the limits the caller set. The driver would reach the
           same answer, only after the allocation. */
        if (s->max_output != 0 && s->expected > s->max_output) {
            return ZU_ERR_OUTPUT_LIMIT;
        }
        if (s->expected > (uint64_t) INT_MAX) {
            return ZU_ERR_INVALID_DATA;   /* no LZ4 block decodes to this */
        }
        const size_t want = (size_t) s->expected;
        const size_t avail_in  = buf->src_size - buf->src_pos;
        const size_t avail_out = buf->dst_size - buf->dst_pos;

        /* One-shot: decode straight into the caller's window. */
        if (s->in_len == 0 && avail_out >= want) {
            if (avail_in == 0) {
                return ZU_ERR_INVALID_DATA;
            }
            if (avail_in > zu_int_lz4b_decode_in_max()) {
                return ZU_ERR_UNSUPPORTED;   /* as in zu_int_lz4b_gather() */
            }
            int r = LZ4_decompress_safe(
                (const char *) (buf->src + buf->src_pos),
                (char *) ((buf->dst == NULL) ? ZU_INT_LZ4_NO_OUTPUT
                                             : buf->dst + buf->dst_pos),
                (int) avail_in, (int) want);
            if (r < 0 || (size_t) r != want) {
                return ZU_ERR_INVALID_DATA;
            }
            buf->src_pos += avail_in;
            buf->dst_pos += want;
            s->done = 1;
            return ZU_STREAM_END;
        }

        zu_status gs = zu_int_lz4b_gather(s, buf);
        if (gs != ZU_OK) { return gs; }
        if (s->in_len == 0) { return ZU_ERR_INVALID_DATA; }
        gs = zu_int_lz4b_stage(s, want);
        if (gs != ZU_OK) { return gs; }
        int r = LZ4_decompress_safe((const char *) s->in,
                                    (char *) ((want == 0) ? ZU_INT_LZ4_NO_OUTPUT
                                                          : s->stage),
                                    (int) s->in_len, (int) want);
        if (r < 0 || (size_t) r != want) {
            return ZU_ERR_INVALID_DATA;
        }
        s->stage_len = want;
    } else {
        zu_status gs = zu_int_lz4b_gather(s, buf);
        if (gs != ZU_OK) { return gs; }
        /* An LZ4 block is at least one token byte, even for no data. */
        if (s->in_len == 0) { return ZU_ERR_INVALID_DATA; }
        size_t got = 0;
        gs = zu_int_lz4b_search(s, &got);
        if (gs != ZU_OK) { return gs; }
        s->stage_len = got;
    }

    s->stage_pos = 0;
    s->done = 1;
    free(s->in);
    s->in = NULL;
    s->in_cap = s->in_len = 0;
    return zu_int_lz4_drain(s, buf) ? ZU_STREAM_END : ZU_NEED_OUTPUT;
}

static zu_status lz4b_bound(int32_t level, size_t n, size_t *out)
{
    (void) level;
    if (out == NULL || n > (size_t) LZ4_MAX_INPUT_SIZE) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    int b = LZ4_compressBound((int) n);
    if (b <= 0) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    *out = (size_t) b;
    return ZU_OK;
}

/* -- vtables ------------------------------------------------------------- */

/* The LZ4 frame format's magic, 0x184D2204, little-endian. */
static const uint8_t zu_int_lz4f_magic[4] = { 0x04, 0x22, 0x4D, 0x18 };

const zu_codec_vtable zu_int_codec_lz4_frame = {
    (uint32_t) sizeof(zu_codec_vtable),
    (uint32_t) ZU_CODEC_LZ4_FRAME,
    "lz4-frame",
    NULL,                 /* not an HTTP content-coding */
    "zukomp",
    ZU_INT_LZ4_LEVEL_MIN, ZU_INT_LZ4_LEVEL_MAX, ZU_INT_LZ4_LEVEL_DEFAULT,
    ZU_CAN_ENCODE | ZU_CAN_DECODE | ZU_CAN_FLUSH,
    zu_int_lz4f_magic, sizeof(zu_int_lz4f_magic), 0, NULL,
    lz4f_encoder_new, lz4f_encoder_process, lz4f_encoder_reset, lz4_free,
    lz4f_decoder_new, lz4f_decoder_process, lz4f_decoder_reset, lz4_free,
    lz4f_bound,
    /* level_fast / level_best. "fast" is the default fast compressor, not a
       negative level: those trade ratio away steeply, and "fast" should
       still mean "compress". "best" is the top of the HC range. */
    1, LZ4HC_CLEVEL_MAX
};

const zu_codec_vtable zu_int_codec_lz4_block = {
    (uint32_t) sizeof(zu_codec_vtable),
    (uint32_t) ZU_CODEC_LZ4_BLOCK,
    "lz4-block",
    NULL,
    "zukomp",
    ZU_INT_LZ4_LEVEL_MIN, ZU_INT_LZ4_LEVEL_MAX, ZU_INT_LZ4_LEVEL_DEFAULT,
    /* No ZU_CAN_FLUSH: a block cannot be emitted until all of it is known. */
    ZU_CAN_ENCODE | ZU_CAN_DECODE,
    NULL, 0, 0, NULL,     /* headerless, so never detectable (design 5) */
    lz4b_encoder_new, lz4b_encoder_process, lz4b_encoder_reset, lz4_free,
    lz4b_decoder_new, lz4b_decoder_process, lz4b_decoder_reset, lz4_free,
    lz4b_bound,
    1, LZ4HC_CLEVEL_MAX
};
