/* The DEFLATE family: `deflate-raw` (RFC 1951) and `zlib` (RFC 1950).
 *
 * One engine, two vtables. The engine drives miniz's streaming API at
 * window_bits = -15, i.e. headerless DEFLATE, and the zlib wrapper -- the
 * two-byte header and the Adler-32 trailer -- is implemented here rather
 * than delegated to miniz.
 *
 * That is a deliberate cost. Letting miniz own the wrapper would be less
 * code, but mz_inflate() reports a corrupt Adler-32 and corrupt compressed
 * data with the same MZ_DATA_ERROR, and design 24 criterion 6 requires
 * every checksum failure to surface as zukomp_checksum_error, distinctly.
 * Owning the wrapper also means Stage 7's gzip wrapper reuses this
 * structure instead of inventing a parallel one.
 *
 * Every state machine here has to survive one-byte input and output
 * buffers, because that is what the chunk-boundary sweeps do to it. Hence
 * the header and trailer are themselves streamed, byte at a time if that is
 * all the room there is. */
#include <string.h>

#include "miniz.h"
#include "zu_internal.h"

typedef enum {
    WRAP_NONE = 0,     /* deflate-raw */
    WRAP_ZLIB = 1,
    WRAP_GZIP = 2
} wrap_kind;

/* Where the wrapper is, independent of where the DEFLATE engine is. */
typedef enum {
    ST_HEADER = 0,     /* emitting or consuming the wrapper header */
    ST_BODY,           /* inside the DEFLATE stream */
    ST_TRAILER,        /* emitting or consuming the checksum trailer */
    ST_MEMBER_END,     /* a member finished; is another one coming? */
    ST_DONE
} wrap_state;

typedef struct {
    mz_stream   mz;
    int         mz_live;      /* has deflateInit/inflateInit been called? */
    int         encoder;
    wrap_kind   wrap;
    wrap_state  state;
    int32_t     level;

    uint8_t     hdr[ZU_INT_GZIP_HEADER_LEN];
    size_t      hdr_len;
    size_t      hdr_pos;

    uint8_t     tail[8];      /* zlib: 4 (Adler-32); gzip: 8 (CRC-32 + ISIZE) */
    size_t      tail_len;
    size_t      tail_pos;

    mz_ulong    checksum;     /* Adler-32 or CRC-32 over the *uncompressed*
                                 bytes, depending on the wrapper */
    uint64_t    uncompressed; /* for gzip's ISIZE */
    zu_int_gzip_header gz;    /* decoder-side gzip header parser */
    uint32_t    dec_flags;    /* ZU_DEC_* from the decoder options */
    /* A 0x1F consumed while probing for a following gzip member whose
       second magic byte had not arrived yet. See ST_MEMBER_END. */
    int         probe_magic;
    /* A decoded byte taken by the stall probe in ST_BODY and owed to the
       caller's next output window; owed_end says miniz ended the stream
       with it. See the probe for why. owed_end is a guard more than a
       need: once tinfl reaches DONE it stays there, so the next
       mz_inflate() would report MZ_STREAM_END on its own. */
    uint8_t     owed;
    int         has_owed;
    int         owed_end;
} deflate_state;

/* -- the miniz slice (zu_internal.h, #73) --------------------------------- */

#define ZU_INT_DEFLATE_SLICE ((size_t) 0x7FFFFFFFu)

#ifdef ZU_INT_ARCHIVE
/* libzukomp.a has no test seam: it holds no writable global (#173), and
   the seam is set only from zukomp_test.c, which the archive omits. */
size_t zu_int_deflate_slice_max(void)
{
    return ZU_INT_DEFLATE_SLICE;
}
#else
static size_t zu_int_deflate_test_slice = 0;

size_t zu_int_deflate_slice_max(void)
{
    return zu_int_deflate_test_slice != 0 ? zu_int_deflate_test_slice
                                          : ZU_INT_DEFLATE_SLICE;
}

size_t zu_int_deflate_set_test_slice(size_t slice)
{
    const size_t prev = zu_int_deflate_test_slice;
    zu_int_deflate_test_slice = (slice <= ZU_INT_DEFLATE_SLICE) ? slice : 0;
    return prev;
}
#endif

/* -- status mapping ------------------------------------------------------ */

static zu_status zu_int_from_mz(int mz)
{
    switch (mz) {
    case MZ_OK:            return ZU_OK;
    case MZ_STREAM_END:    return ZU_STREAM_END;
    case MZ_BUF_ERROR:     return ZU_OK;   /* "no progress"; the caller decides */
    case MZ_DATA_ERROR:    return ZU_ERR_INVALID_DATA;
    case MZ_MEM_ERROR:     return ZU_ERR_MEMORY;
    case MZ_PARAM_ERROR:   return ZU_ERR_INVALID_ARGUMENT;
    case MZ_STREAM_ERROR:  return ZU_ERR_INVALID_DATA;
    case MZ_NEED_DICT:     return ZU_ERR_UNSUPPORTED;  /* preset dictionaries */
    default:               return ZU_ERR_INTERNAL;
    }
}

static int zu_int_to_mz_flush(zu_flush f)
{
    switch (f) {
    case ZU_FLUSH:  return MZ_SYNC_FLUSH;
    case ZU_FINISH: return MZ_FINISH;
    case ZU_RUN:    default: return MZ_NO_FLUSH;
    }
}

/* -- the zlib wrapper, byte for byte ------------------------------------- */

/* RFC 1950 section 2.2. CINFO 7 is a 32K window, which is what miniz uses;
   FLEVEL is advisory only, and FCHECK exists to make the first two bytes a
   multiple of 31. */
static void zu_int_zlib_header(uint8_t out[2], int32_t level)
{
    const uint8_t cmf = 0x78;          /* CM = 8 (deflate), CINFO = 7 (32K) */
    uint8_t flevel;
    if (level <= 1)      { flevel = 0; }
    else if (level <= 5) { flevel = 1; }
    else if (level == 6) { flevel = 2; }
    else                 { flevel = 3; }

    uint8_t flg = (uint8_t) (flevel << 6);
    uint16_t check = (uint16_t) (((uint16_t) cmf << 8) | flg);
    uint8_t rem = (uint8_t) (check % 31);
    if (rem != 0) {
        flg = (uint8_t) (flg + (31 - rem));
    }
    out[0] = cmf;
    out[1] = flg;
}

static zu_status zu_int_zlib_check_header(const uint8_t hdr[2])
{
    const uint8_t cmf = hdr[0], flg = hdr[1];
    if ((cmf & 0x0F) != 8) {
        return ZU_ERR_INVALID_DATA;                 /* CM must be DEFLATE */
    }
    if (((cmf >> 4) & 0x0F) > 7) {
        return ZU_ERR_INVALID_DATA;                 /* window > 32K */
    }
    if (((((uint16_t) cmf) << 8) | flg) % 31 != 0) {
        return ZU_ERR_INVALID_DATA;                 /* FCHECK */
    }
    if (flg & 0x20) {
        /* A preset dictionary we do not have. Unsupported rather than
           invalid: the stream is well-formed, we just cannot decode it. */
        return ZU_ERR_UNSUPPORTED;
    }
    return ZU_OK;
}

/* zlib carries Adler-32, gzip carries CRC-32. Both run over the
   uncompressed bytes, so only the function differs. */
static mz_ulong zu_int_checksum_init(wrap_kind w)
{
    return (w == WRAP_GZIP) ? mz_crc32(0, NULL, 0) : mz_adler32(0, NULL, 0);
}

static mz_ulong zu_int_checksum_update(wrap_kind w, mz_ulong v,
                                       const uint8_t *p, size_t n)
{
    if (n == 0) {
        return v;
    }
    return (w == WRAP_GZIP) ? mz_crc32(v, p, n) : mz_adler32(v, p, n);
}

/* -- lifecycle ----------------------------------------------------------- */

static zu_status zu_int_deflate_new(void **out, wrap_kind wrap, int encoder,
                                    int32_t level, uint32_t dec_flags)
{
    if (out == NULL) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    deflate_state *s = calloc(1, sizeof(*s));
    if (s == NULL) {
        return ZU_ERR_MEMORY;
    }
    s->encoder   = encoder;
    s->wrap      = wrap;
    s->dec_flags = dec_flags;
    s->level   = (level == ZU_LEVEL_DEFAULT) ? MZ_DEFAULT_LEVEL : level;
    s->checksum = zu_int_checksum_init(wrap);

    int mz;
    if (encoder) {
        /* Negative window_bits selects headerless DEFLATE. The wrapper, if
           any, is ours. */
        mz = mz_deflateInit2(&s->mz, (int) s->level, MZ_DEFLATED,
                             -MZ_DEFAULT_WINDOW_BITS, 9, MZ_DEFAULT_STRATEGY);
    } else {
        mz = mz_inflateInit2(&s->mz, -MZ_DEFAULT_WINDOW_BITS);
    }
    if (mz != MZ_OK) {
        free(s);
        return zu_int_from_mz(mz);
    }
    s->mz_live = 1;

    switch (wrap) {
    case WRAP_ZLIB:
        s->state    = ST_HEADER;
        s->hdr_len  = 2;
        s->tail_len = 4;
        if (encoder) {
            zu_int_zlib_header(s->hdr, s->level);
        }
        break;
    case WRAP_GZIP:
        s->state    = ST_HEADER;
        s->hdr_len  = ZU_INT_GZIP_HEADER_LEN;
        s->tail_len = 8;
        if (encoder) {
            zu_int_gzip_write_header(s->hdr);
        } else {
            zu_int_gzip_header_init(&s->gz);
        }
        break;
    case WRAP_NONE:
    default:
        s->state    = ST_BODY;
        s->tail_len = 0;
        break;
    }
    *out = s;
    return ZU_OK;
}

static zu_status deflate_raw_encoder_new(void **st, const zu_encoder_opts *o)
{ return zu_int_deflate_new(st, WRAP_NONE, 1, o->level, 0); }
static zu_status deflate_raw_decoder_new(void **st, const zu_decoder_opts *o)
{ return zu_int_deflate_new(st, WRAP_NONE, 0, ZU_LEVEL_DEFAULT, o->flags); }
static zu_status zlib_encoder_new(void **st, const zu_encoder_opts *o)
{ return zu_int_deflate_new(st, WRAP_ZLIB, 1, o->level, 0); }
static zu_status zlib_decoder_new(void **st, const zu_decoder_opts *o)
{ return zu_int_deflate_new(st, WRAP_ZLIB, 0, ZU_LEVEL_DEFAULT, o->flags); }
static zu_status gzip_encoder_new(void **st, const zu_encoder_opts *o)
{ return zu_int_deflate_new(st, WRAP_GZIP, 1, o->level, 0); }
static zu_status gzip_decoder_new(void **st, const zu_decoder_opts *o)
{ return zu_int_deflate_new(st, WRAP_GZIP, 0, ZU_LEVEL_DEFAULT, o->flags); }

static void deflate_free(void *st)
{
    deflate_state *s = st;
    if (s == NULL) {
        return;
    }
    if (s->mz_live) {
        if (s->encoder) { mz_deflateEnd(&s->mz); } else { mz_inflateEnd(&s->mz); }
    }
    free(s);
}

static zu_status zu_int_deflate_reset(void *st, int32_t level)
{
    deflate_state *s = st;
    if (s == NULL) {
        return ZU_ERR_INVALID_ARGUMENT;
    }

    /* ZU_LEVEL_DEFAULT on a reset means "whatever this stream was built
       with", not "the codec default": a reset re-parameterises one stream,
       and saying nothing must change nothing. */
    const int32_t want = (s->encoder && level != ZU_LEVEL_DEFAULT)
                       ? level : s->level;

    int mz;
    if (s->encoder && want != s->level) {
        /* mz_deflateReset() re-runs tdefl_init() with the flags baked in at
           mz_deflateInit2() time, so it does *not* re-apply the level: only
           a full re-init does. Resetting alone would leave the payload at
           the old level while zu_int_zlib_header() advertises the new one
           in FLEVEL -- output that is silently not what was asked for. */
        mz_deflateEnd(&s->mz);
        memset(&s->mz, 0, sizeof(s->mz));
        s->mz_live = 0;
        mz = mz_deflateInit2(&s->mz, (int) want, MZ_DEFLATED,
                             -MZ_DEFAULT_WINDOW_BITS, 9, MZ_DEFAULT_STRATEGY);
        if (mz != MZ_OK) {
            return zu_int_from_mz(mz);
        }
        s->mz_live = 1;
        s->level   = want;
    } else {
        mz = s->encoder ? mz_deflateReset(&s->mz) : mz_inflateReset(&s->mz);
        if (mz != MZ_OK) {
            return zu_int_from_mz(mz);
        }
    }
    s->checksum     = zu_int_checksum_init(s->wrap);
    s->uncompressed = 0;
    s->hdr_pos      = 0;
    s->tail_pos     = 0;
    s->has_owed     = 0;
    s->owed_end     = 0;
    /* A half-finished member probe belongs to the stream being left
       behind. The one caller that resets mid-probe re-establishes it
       immediately afterwards. */
    s->probe_magic  = 0;
    switch (s->wrap) {
    case WRAP_ZLIB:
        s->state = ST_HEADER;
        if (s->encoder) { zu_int_zlib_header(s->hdr, s->level); }
        break;
    case WRAP_GZIP:
        s->state = ST_HEADER;
        if (s->encoder) { zu_int_gzip_write_header(s->hdr); }
        else            { zu_int_gzip_header_init(&s->gz); }
        break;
    case WRAP_NONE:
    default:
        s->state = ST_BODY;
        break;
    }
    return ZU_OK;
}

static zu_status deflate_encoder_reset(void *st, const zu_encoder_opts *o)
{ return zu_int_deflate_reset(st, o != NULL ? o->level : ZU_LEVEL_DEFAULT); }
static zu_status deflate_decoder_reset(void *st, const zu_decoder_opts *o)
{
    deflate_state *s = st;
    if (s != NULL && o != NULL) { s->dec_flags = o->flags; }
    return zu_int_deflate_reset(st, ZU_LEVEL_DEFAULT);
}

/* -- process ------------------------------------------------------------- */

/* miniz reported MZ_STREAM_END for the body. Sets up the trailer -- and,
   encoding, computes it -- and returns ZU_OK to carry on with it, or
   ZU_STREAM_END for a raw stream, which has none. */
static zu_status zu_int_deflate_body_end(deflate_state *s)
{
    if (s->wrap == WRAP_NONE) {
        s->state = ST_DONE;
        return ZU_STREAM_END;
    }
    if (s->encoder) {
        uint32_t c = (uint32_t) s->checksum;
        if (s->wrap == WRAP_ZLIB) {
            /* RFC 1950: Adler-32, big-endian. */
            s->tail[0] = (uint8_t) (c >> 24);
            s->tail[1] = (uint8_t) (c >> 16);
            s->tail[2] = (uint8_t) (c >> 8);
            s->tail[3] = (uint8_t) c;
        } else {
            /* RFC 1952: CRC-32 then ISIZE, both little-endian. ISIZE is
               the input length modulo 2^32, by definition, not an error
               for inputs above 4 GiB. */
            uint32_t isize = (uint32_t) (s->uncompressed & 0xFFFFFFFFu);
            s->tail[0] = (uint8_t) c;
            s->tail[1] = (uint8_t) (c >> 8);
            s->tail[2] = (uint8_t) (c >> 16);
            s->tail[3] = (uint8_t) (c >> 24);
            s->tail[4] = (uint8_t) isize;
            s->tail[5] = (uint8_t) (isize >> 8);
            s->tail[6] = (uint8_t) (isize >> 16);
            s->tail[7] = (uint8_t) (isize >> 24);
        }
    }
    s->tail_pos = 0;
    s->state = ST_TRAILER;
    return ZU_OK;
}

/* Both directions share this shape: move wrapper bytes when the wrapper
   needs moving, otherwise turn the crank on miniz, and keep going until
   neither can make progress. Returning the right "why did you stop" status
   matters more than it looks: get it wrong and the driver either spins or
   stops early with a silently truncated result. */
static zu_status deflate_process(void *st, zu_buffer *buf, zu_flush flush)
{
    deflate_state *s = st;
    if (s == NULL || buf == NULL) {
        return ZU_ERR_INVALID_ARGUMENT;
    }

    for (;;) {
        size_t avail_in  = buf->src_size - buf->src_pos;
        size_t avail_out = buf->dst_size - buf->dst_pos;

        if (s->state == ST_DONE) {
            return ZU_STREAM_END;
        }

        if (s->state == ST_HEADER) {
            if (s->encoder) {
                if (s->hdr_pos < s->hdr_len) {
                    if (avail_out == 0) { return ZU_NEED_OUTPUT; }
                    buf->dst[buf->dst_pos++] = s->hdr[s->hdr_pos++];
                    continue;
                }
            } else if (s->wrap == WRAP_GZIP) {
                /* Variable length, so the parser -- not a byte count --
                   decides when the header is finished. */
                if (avail_in == 0) {
                    return (flush == ZU_FINISH) ? ZU_ERR_TRUNCATED
                                                : ZU_NEED_INPUT;
                }
                int done = 0;
                zu_status hs = zu_int_gzip_header_feed(
                    &s->gz, buf->src[buf->src_pos++], &done);
                if (hs != ZU_OK) { return hs; }
                if (!done) { continue; }
            } else {
                if (s->hdr_pos < s->hdr_len) {
                    if (avail_in == 0) {
                        return (flush == ZU_FINISH) ? ZU_ERR_TRUNCATED
                                                    : ZU_NEED_INPUT;
                    }
                    s->hdr[s->hdr_pos++] = buf->src[buf->src_pos++];
                    continue;
                }
                zu_status hs = zu_int_zlib_check_header(s->hdr);
                if (hs != ZU_OK) { return hs; }
            }
            s->state = ST_BODY;
            continue;
        }

        if (s->state == ST_BODY) {
            /* An encoder with nowhere to put a byte is always output-starved
               -- DEFLATE emits at least the block header -- and mz_deflate()
               rejects a zero-size output buffer outright. A *decoder* is a
               different question: a stream whose remaining output is empty
               still has to reach MZ_STREAM_END before the trailer can be
               read, so asking miniz with no room is how "finished" is told
               apart from "would have exceeded the cap". Returning
               ZU_NEED_OUTPUT unconditionally here reported decoding an empty
               payload into a zero-capacity sink as an output-limit error. */
            if (avail_out == 0 && s->encoder) {
                return ZU_NEED_OUTPUT;
            }

            /* The byte the stall probe below took is the caller's next
               output byte, ahead of anything miniz still holds. */
            if (s->has_owed) {
                /* dst is never NULL with room left: zu_stream.c refuses a
                   NULL dst with a nonzero size. Said here too, for
                   -fanalyzer, which cannot see that check. */
                if (avail_out == 0 || buf->dst == NULL) {
                    return ZU_NEED_OUTPUT;
                }
                uint8_t *at = zu_int_at(buf->dst, buf->dst_pos);
                *at = s->owed;
                if (s->wrap != WRAP_NONE) {
                    s->checksum = zu_int_checksum_update(s->wrap, s->checksum, at, 1);
                    s->uncompressed += 1;
                }
                buf->dst_pos += 1;
                s->has_owed = 0;
                if (s->owed_end) {
                    s->owed_end = 0;
                    if (zu_int_deflate_body_end(s) == ZU_STREAM_END) {
                        return ZU_STREAM_END;
                    }
                }
                continue;
            }

            /* Never hand miniz a NULL next_in, even with avail_in == 0:
               tinfl computes `pIn_buf_next + *pIn_buf_size` unguarded (it
               does guard the output pointer), which UBSan flags as
               arithmetic on a null pointer. Pointing at a static byte it
               is not permitted to read keeps the fix on our side of the
               boundary rather than adding a second vendored patch. */
            static const unsigned char zu_int_no_input[1] = { 0 };
            const unsigned char *next_in =
                (buf->src == NULL) ? zu_int_no_input
                                   : (const unsigned char *) (buf->src + buf->src_pos);

            const size_t slice = zu_int_deflate_slice_max();
            s->mz.next_in   = next_in;
            s->mz.avail_in  = (unsigned int) ((avail_in > slice)
                                              ? slice : avail_in);
            /* Same reasoning as next_in, from the other side: mz_inflate()
               memcpy()s into next_out even when it is copying zero bytes,
               and a NULL destination is undefined behaviour UBSan flags.
               const, so that libzukomp.a holds no writable global (#173):
               with avail_out 0 nothing is ever written through it. */
            static const unsigned char zu_int_no_output[1] = { 0 };
            unsigned char *next_out =
                (buf->dst == NULL) ? (unsigned char *) zu_int_no_output
                                   : (unsigned char *) zu_int_at(buf->dst, buf->dst_pos);

            s->mz.next_out  = next_out;
            s->mz.avail_out = (unsigned int) ((avail_out > slice)
                                              ? slice : avail_out);

            const unsigned int in_before  = s->mz.avail_in;
            const unsigned int out_before = s->mz.avail_out;

            int mz_flush = zu_int_to_mz_flush(flush);
            if (avail_in > slice && mz_flush == MZ_FINISH) {
                /* miniz sees only the slice, and MZ_FINISH tells it the
                   slice is all there is. The encoder then ended the stream
                   after 2^31 - 1 bytes, with a trailer computed over that
                   prefix, so the output was a valid, silently truncated
                   stream (#73); the decoder would report the rest of a
                   valid body as corrupt. Input remains, so this is not the
                   last call. */
                mz_flush = MZ_NO_FLUSH;
            }
            if (!s->encoder && mz_flush == MZ_FINISH) {
                /* The decoder never hands miniz MZ_FINISH, on any call.
                 *
                 * On the *first* call mz_inflate() has a fast path that
                 * assumes the output buffer is large enough for the entire
                 * result. When it is not -- a zero-byte sink, or one sized
                 * from a wrong Content-Length -- miniz does not merely
                 * return MZ_BUF_ERROR, it marks the stream permanently
                 * failed, so the next call reports MZ_DATA_ERROR and a
                 * capacity problem is misreported as corrupt input.
                 *
                 * On a later call MZ_FINISH runs tinfl without
                 * TINFL_FLAG_HAS_MORE_INPUT, so a short body fails the
                 * moment its input runs out -- while bytes it already
                 * decoded still sit in miniz's dictionary, undelivered. The
                 * same truncated stream then gave up 131072 bytes before
                 * the error when ZU_FINISH came with the final bytes and
                 * all 153319 when it came on a later empty call (#68's
                 * FINISH-order oracle).
                 *
                 * MZ_SYNC_FLUSH takes the ordinary streaming path instead:
                 * it still reports MZ_STREAM_END when the stream ends, and a
                 * short body is classified below, once miniz has delivered
                 * everything it can and stalls with no input left. */
                mz_flush = MZ_SYNC_FLUSH;
            }

            int mz = s->encoder ? mz_deflate(&s->mz, mz_flush)
                                : mz_inflate(&s->mz, mz_flush);

            const size_t used     = in_before - s->mz.avail_in;
            const size_t produced = out_before - s->mz.avail_out;

            /* The checksum is over uncompressed bytes: that is the input
               when encoding and the output when decoding. */
            if (s->wrap != WRAP_NONE) {
                if (s->encoder) {
                    s->checksum = zu_int_checksum_update(
                        s->wrap, s->checksum, zu_int_cat(buf->src, buf->src_pos), used);
                    s->uncompressed += (uint64_t) used;
                } else {
                    s->checksum = zu_int_checksum_update(
                        s->wrap, s->checksum, zu_int_at(buf->dst, buf->dst_pos), produced);
                    s->uncompressed += (uint64_t) produced;
                }
            }
            buf->src_pos += used;
            buf->dst_pos += produced;

            if (mz == MZ_STREAM_END) {
                if (zu_int_deflate_body_end(s) == ZU_STREAM_END) {
                    return ZU_STREAM_END;
                }
                continue;
            }
            if (mz != MZ_OK && mz != MZ_BUF_ERROR) {
                return zu_int_from_mz(mz);
            }
            /* A sync flush is finished once every input byte is taken and
               miniz stopped short of the output room it was given: what it
               held is on the wire. Calling again is not a no-op. Unlike
               zlib, which answers a second flush with no new input with
               Z_BUF_ERROR, mz_deflate() emits another empty stored block
               every time, so looping while it produced output filled the
               caller's whole window with them (#91). ZU_NEED_INPUT, as
               zstd and lz4-frame answer a finished flush: ZU_OK is not a
               status process() returns, and a C caller flushing "until
               ZU_NEED_INPUT" never left its loop here (#136). */
            if (s->encoder && flush == ZU_FLUSH &&
                buf->src_pos == buf->src_size && s->mz.avail_out > 0) {
                return ZU_NEED_INPUT;
            }
            if (used == 0 && produced == 0) {
                /* miniz could not move. Decide why, so the driver knows
                   whether to refill, drain, or give up. */
                if (avail_out == 0) {
                    /* Nowhere to write is not the same as nothing to read:
                       reporting ZU_ERR_TRUNCATED below would blame the input
                       for a stall the output caused.
                     *
                     * But with no input left either, the stall is
                     * ambiguous, as it is for the framed codecs
                     * (zu_int_frames_stalled()). A stream that ends exactly
                     * at max_output or the expected size has its last
                     * output byte written and its end-of-block code still
                     * unread, in the next input chunk; "output" here turned
                     * that valid stream into the driver's limit error (#64).
                     * Answering "input" for every such stall fixed that and
                     * broke the opposite case: mz_inflate() decodes into
                     * its own 32 KiB dictionary whatever room the caller
                     * has, so a short, highly compressed input is taken
                     * whole while most of its output is still to come.
                     * 1 MiB of zeros in a 4 KiB window came back as
                     * ZU_NEED_INPUT after 33 KiB, and a streaming caller
                     * that waited for input stalled with the rest owed.
                     *
                     * So ask miniz for one byte, the way
                     * zu_int_frames_stalled() asks libzstd and liblz4. A
                     * byte means output is pending: it is owed to the next
                     * window, and the answer is output. Nothing means more
                     * input is needed -- or, at ZU_FINISH, that the body is
                     * short (design 7). */
                    if (!s->encoder && buf->src_pos == buf->src_size) {
                        s->mz.next_in   = next_in;
                        s->mz.avail_in  = 0;
                        s->mz.next_out  = &s->owed;
                        s->mz.avail_out = 1;
                        const int pm = mz_inflate(&s->mz, MZ_SYNC_FLUSH);
                        if (pm != MZ_OK && pm != MZ_BUF_ERROR &&
                            pm != MZ_STREAM_END) {
                            return zu_int_from_mz(pm);
                        }
                        if (s->mz.avail_out == 0) {
                            s->has_owed = 1;
                            s->owed_end = (pm == MZ_STREAM_END);
                            return ZU_NEED_OUTPUT;
                        }
                        if (pm == MZ_STREAM_END) {
                            if (zu_int_deflate_body_end(s) == ZU_STREAM_END) {
                                return ZU_STREAM_END;
                            }
                            continue;
                        }
                        return (flush == ZU_FINISH) ? ZU_ERR_INVALID_DATA
                                                    : ZU_NEED_INPUT;
                    }
                    return ZU_NEED_OUTPUT;
                }
                if (buf->src_pos == buf->src_size) {
                    if (flush != ZU_FINISH) { return ZU_NEED_INPUT; }
                    /* Told there is no more input, yet the stream has not
                       ended: the input is short. Reporting success here is
                       exactly the silent-truncation bug design 24 criterion
                       5 exists to prevent. */
                    return s->encoder ? ZU_ERR_INTERNAL : ZU_ERR_INVALID_DATA;
                }
                return ZU_NEED_OUTPUT;
            }
            continue;
        }

        if (s->state == ST_MEMBER_END) {
            /* One member is complete. RFC 1952 permits another to follow
               immediately, and standard tools produce exactly that, so
               "the trailer ended" is not the same question as "the stream
               ended". Retrofitting this into a finished state machine is
               why design 17 insisted on building it in.
             *
             * Deciding requires knowing whether more input exists, which
             * during streaming is only knowable at ZU_FINISH -- before
             * that, an empty buffer means "not yet", not "no more". */
            const int concat = (s->wrap == WRAP_GZIP) &&
                               (s->dec_flags & ZU_DEC_CONCAT_MEMBERS) &&
                               !s->encoder;

            if (!concat || avail_in == 0) {
                if (avail_in == 0 && !s->encoder && concat &&
                    flush != ZU_FINISH) {
                    return ZU_NEED_INPUT;   /* another member may follow */
                }
                s->state = ST_DONE;
                /* Input ended on a lone 0x1F we had to consume to keep the
                   driver feeding. src_pos cannot express that byte any
                   more, so the codec has to apply the policy itself --
                   otherwise the same trailing byte would be reported at a
                   large chunk size and silently accepted at in_chunk = 1. */
                if (s->probe_magic) {
                    s->probe_magic = 0;
                    if (s->dec_flags & ZU_DEC_REJECT_TRAILING) {
                        return ZU_ERR_TRAILING;
                    }
                }
                return ZU_STREAM_END;
            }

            /* Bytes remain. A following member must start with the gzip
               magic; anything else is trailing junk, and saying so is far
               more useful than reporting a malformed member header.
             *
             * The magic is TWO bytes, and deciding on the first alone was a
             * bug: any tail starting with 0x1F was committed to as a member,
             * so `1f 00` came back as zukomp_invalid_data instead of
             * zukomp_trailing_bytes -- and with trailing rejection switched
             * off, data the caller had explicitly elected to ignore failed
             * the decode outright. The policy a tail receives must not
             * depend on its first byte happening to be 0x1F.
             *
             * The awkward part is that the two bytes can arrive in separate
             * buffers -- the sweeps run at one byte per call -- and the
             * driver only refills once the codec has consumed everything,
             * so "wait without consuming" would deadlock. Hence: decide
             * without consuming whenever both bytes are visible, and
             * otherwise hold the 0x1F in probe_magic. */
            if (!s->probe_magic) {
                if (buf->src[buf->src_pos] != 0x1F) {
                    s->state = ST_DONE;
                    return ZU_STREAM_END;   /* unconsumed: src_pos exact */
                }
                if (avail_in >= 2) {
                    if (buf->src[buf->src_pos + 1] != 0x8B) {
                        s->state = ST_DONE;
                        return ZU_STREAM_END;   /* still exact */
                    }
                    /* Both bytes present: leave them for the header
                       parser, which consumes the magic itself. */
                    zu_status rs = zu_int_deflate_reset(s, ZU_LEVEL_DEFAULT);
                    if (rs != ZU_OK) { return rs; }
                    continue;
                }
                if (flush == ZU_FINISH) {
                    /* Nothing more is coming, so a lone 0x1F cannot begin a
                       member. Leaving it unconsumed keeps src_pos exact and
                       lets the driver apply the trailing policy. */
                    s->state = ST_DONE;
                    return ZU_STREAM_END;
                }
                /* One byte, more may follow. Consume it so the driver
                   refills, and remember we are mid-probe. */
                buf->src_pos++;
                s->probe_magic = 1;
                return ZU_NEED_INPUT;
            }

            /* Holding a 0x1F from an earlier buffer. */
            if (buf->src[buf->src_pos] != 0x8B) {
                /* The mismatching byte is still unconsumed, so the driver
                   sees a tail and applies the policy. The held 0x1F is not
                   counted in it -- ZU_ERR_TRAILING reports no count, so
                   this is invisible to callers. */
                s->probe_magic = 0;
                s->state = ST_DONE;
                return ZU_STREAM_END;
            }
            /* Magic confirmed across a buffer boundary. The 0x1F is already
               consumed, so hand it to the freshly reset header parser
               directly; the 0x8B is then consumed from the buffer by the
               ordinary ST_HEADER path. */
            {
                zu_status rs = zu_int_deflate_reset(s, ZU_LEVEL_DEFAULT);
                if (rs != ZU_OK) { return rs; }
                s->probe_magic = 0;
                int hdone = 0;
                rs = zu_int_gzip_header_feed(&s->gz, 0x1F, &hdone);
                if (rs != ZU_OK) { return rs; }
            }
            continue;
        }

        /* ST_TRAILER */
        if (s->encoder) {
            if (s->tail_pos < s->tail_len) {
                if (avail_out == 0) { return ZU_NEED_OUTPUT; }
                buf->dst[buf->dst_pos++] = s->tail[s->tail_pos++];
                continue;
            }
            s->state = ST_DONE;
            return ZU_STREAM_END;
        }

        if (s->tail_pos < s->tail_len) {
            if (avail_in == 0) {
                return (flush == ZU_FINISH) ? ZU_ERR_TRUNCATED : ZU_NEED_INPUT;
            }
            s->tail[s->tail_pos++] = buf->src[buf->src_pos++];
            continue;
        }
        if (s->wrap == WRAP_ZLIB) {
            uint32_t want_adler = ((uint32_t) s->tail[0] << 24) |
                                  ((uint32_t) s->tail[1] << 16) |
                                  ((uint32_t) s->tail[2] << 8)  |
                                  ((uint32_t) s->tail[3]);
            if (want_adler != (uint32_t) s->checksum) {
                return ZU_ERR_CHECKSUM;
            }
        } else {
            uint32_t want_crc = ((uint32_t) s->tail[0])        |
                                ((uint32_t) s->tail[1] << 8)   |
                                ((uint32_t) s->tail[2] << 16)  |
                                ((uint32_t) s->tail[3] << 24);
            uint32_t want_isize = ((uint32_t) s->tail[4])       |
                                  ((uint32_t) s->tail[5] << 8)  |
                                  ((uint32_t) s->tail[6] << 16) |
                                  ((uint32_t) s->tail[7] << 24);
            if (want_crc != (uint32_t) s->checksum) {
                return ZU_ERR_CHECKSUM;
            }
            /* ISIZE is validated against what we actually produced. It is
               never used to size a buffer -- design 20 -- so a lie here
               costs a rejected stream and nothing more. */
            if (want_isize != (uint32_t) (s->uncompressed & 0xFFFFFFFFu)) {
                return ZU_ERR_CHECKSUM;
            }
        }
        s->state = ST_MEMBER_END;
        continue;
    }
}

/* -- bound --------------------------------------------------------------- */

/* Worst case is incompressible input, which DEFLATE emits as stored blocks:
   five bytes of overhead per 65535-byte block. n/64 is comfortably more than
   5*(n/65535) and keeps the arithmetic obvious. */
static zu_status zu_int_deflate_bound(size_t n, size_t wrapper, size_t *out)
{
    if (out == NULL) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    size_t total;
    zu_status st = zu_int_add(n, n / 64, &total);
    if (st != ZU_OK) { return st; }
    st = zu_int_add(total, 64 + wrapper, &total);
    if (st != ZU_OK) { return st; }
    *out = total;
    return ZU_OK;
}

static zu_status deflate_raw_bound(int32_t level, size_t n, size_t *out)
{ (void) level; return zu_int_deflate_bound(n, 0, out); }
static zu_status zlib_bound(int32_t level, size_t n, size_t *out)
{ (void) level; return zu_int_deflate_bound(n, 6, out); }
static zu_status gzip_bound(int32_t level, size_t n, size_t *out)
{ (void) level; return zu_int_deflate_bound(n, ZU_INT_GZIP_HEADER_LEN + 8, out); }

/* -- vtables ------------------------------------------------------------- */

const zu_codec_vtable zu_int_codec_deflate_raw = {
    (uint32_t) sizeof(zu_codec_vtable),
    (uint32_t) ZU_CODEC_DEFLATE_RAW,
    "deflate-raw",
    NULL,                 /* not an HTTP content-coding: `deflate` means zlib */
    "zukomp",
    0, 9, MZ_DEFAULT_LEVEL,
    ZU_CAN_ENCODE | ZU_CAN_DECODE | ZU_CAN_FLUSH,
    NULL, 0, 0, NULL,     /* headerless, so never detectable (design 5) */
    deflate_raw_encoder_new, deflate_process, deflate_encoder_reset, deflate_free,
    deflate_raw_decoder_new, deflate_process, deflate_decoder_reset, deflate_free,
    deflate_raw_bound,
    /* level_fast / level_best. Not level_min: DEFLATE's level 0 is stored
       blocks, so "fast" there would expand the input rather than compress
       it cheaply. 1 is zlib's Z_BEST_SPEED and the fastest level that
       actually compresses. */
    1, 9
};

/* zlib's header is a validity predicate rather than a constant, so it gets a
   sniff callback instead of magic bytes -- and the registry tries predicate
   sniffers last, because a weak check accepts arbitrary bytes happily. */
static int zlib_sniff(const uint8_t *buf, size_t n)
{
    if (n < 2) { return 0; }
    /* Structural check only. A stream with FDICT set *is* zlib, we simply
       cannot decode it without the dictionary -- so detecting it and then
       failing with ZU_ERR_UNSUPPORTED tells the caller far more than
       refusing to recognise it at all. */
    zu_status st = zu_int_zlib_check_header(buf);
    return st == ZU_OK || st == ZU_ERR_UNSUPPORTED;
}

const zu_codec_vtable zu_int_codec_zlib = {
    (uint32_t) sizeof(zu_codec_vtable),
    (uint32_t) ZU_CODEC_ZLIB,
    "zlib",
    "deflate",            /* design 3: the HTTP token `deflate` means zlib */
    "zukomp",
    0, 9, MZ_DEFAULT_LEVEL,
    ZU_CAN_ENCODE | ZU_CAN_DECODE | ZU_CAN_FLUSH,
    NULL, 0, 0, zlib_sniff,
    zlib_encoder_new, deflate_process, deflate_encoder_reset, deflate_free,
    zlib_decoder_new, deflate_process, deflate_decoder_reset, deflate_free,
    zlib_bound,
    /* level_fast / level_best. Not level_min: DEFLATE's level 0 is stored
       blocks, so "fast" there would expand the input rather than compress
       it cheaply. 1 is zlib's Z_BEST_SPEED and the fastest level that
       actually compresses. */
    1, 9
};

/* Unlike zlib's, gzip's header starts with two constant bytes, so it is
   sniffable by magic rather than by predicate -- and magic is tried first,
   because a predicate check accepts arbitrary bytes far too readily. */
static const uint8_t zu_int_gzip_magic[2] = { 0x1F, 0x8B };

const zu_codec_vtable zu_int_codec_gzip = {
    (uint32_t) sizeof(zu_codec_vtable),
    (uint32_t) ZU_CODEC_GZIP,
    "gzip",
    "gzip",
    "zukomp",
    0, 9, MZ_DEFAULT_LEVEL,
    ZU_CAN_ENCODE | ZU_CAN_DECODE | ZU_CAN_FLUSH,
    zu_int_gzip_magic, sizeof(zu_int_gzip_magic), 0, NULL,
    gzip_encoder_new, deflate_process, deflate_encoder_reset, deflate_free,
    gzip_decoder_new, deflate_process, deflate_decoder_reset, deflate_free,
    gzip_bound,
    /* level_fast / level_best. Not level_min: DEFLATE's level 0 is stored
       blocks, so "fast" there would expand the input rather than compress
       it cheaply. 1 is zlib's Z_BEST_SPEED and the fastest level that
       actually compresses. */
    1, 9
};
