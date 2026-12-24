/* The core stream driver.
 *
 * Everything security-relevant lives here rather than in a codec, because
 * this is the one place that sees every byte of every stream through the
 * zu_buffer cursors. A codec cannot forget to enforce max_output, cannot
 * enforce it inconsistently, and a third-party codec nobody here reviewed
 * inherits the protection automatically. That is the single reason the
 * registry sits above the codecs rather than beside them (design 10).
 *
 * The driver owns stream state only. Input and output buffers belong to the
 * caller, and nothing here allocates output. */
#include <stdlib.h>
#include <string.h>

#include "zu_internal.h"

/* Both handles have the same shape; they are distinct types so that a
   decoder cannot be passed to an encoder entry point.
 *
 * The handle lifecycle is the core's, never the codec's (design 9, decision
 * 28). Three fields carry it, and every codec gets the same answers from
 * them:
 *
 *   finished   the stream reached ZU_STREAM_END
 *   finishing  a call has passed ZU_FINISH, so no more input follows and a
 *              later ZU_RUN or ZU_FLUSH is a caller error
 *   failed     the first error the stream produced, ZU_OK until then; once
 *              set, every process() returns it without touching the buffer,
 *              until a reset
 *
 * Before the core owned `failed`, what a handle did after an error was
 * whatever its codec's library did: miniz repeated the error, libzstd and
 * liblz4 reported a different one per call and then decoded fresh input as
 * if nothing had happened, and a failure the core itself raised (a limit,
 * the expected size, trailing bytes) was followed by ZU_STREAM_END. */
struct zu_encoder {
    const zu_codec_vtable *vtable;
    void                  *state;
    zu_encoder_opts        opts;
    int                    finished;
    int                    finishing;
    zu_status              failed;
    zu_status              inject;     /* test seam: see zu_int_encoder_inject() */
};

struct zu_decoder {
    const zu_codec_vtable *vtable;
    void                  *state;
    zu_decoder_opts        opts;
    int                    finished;
    int                    finishing;
    zu_status              failed;
    uint64_t               total_in;   /* cumulative, across process() calls */
    uint64_t               total_out;
    zu_status              inject;     /* test seam: see zu_int_decoder_inject() */
};

/* -- shared validation --------------------------------------------------- */

/* Every status from ZU_ERR_INVALID_ARGUMENT on is an error (design 7). */
static int zu_int_is_error(zu_status st)
{
    return st >= ZU_ERR_INVALID_ARGUMENT;
}

static zu_status zu_int_check_buffer(const zu_buffer *buf)
{
    if (buf == NULL) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    /* A cursor past its own size means the caller corrupted the struct, or
       reused a buffer without resetting. Either way, proceeding would index
       out of bounds. */
    if (buf->src_pos > buf->src_size || buf->dst_pos > buf->dst_size) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    if (buf->src == NULL && buf->src_size != 0) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    if (buf->dst == NULL && buf->dst_size != 0) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    return ZU_OK;
}

static zu_status zu_int_check_flush(zu_flush flush)
{
    if (flush != ZU_RUN && flush != ZU_FLUSH && flush != ZU_FINISH) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    return ZU_OK;
}

/* Resolves a codec to a registered vtable that supports `direction`. */
static zu_status zu_int_resolve(zu_codec codec, uint32_t direction,
                                const zu_codec_vtable **out)
{
    const zu_codec_vtable *v = zu_int_registry_lookup(codec);
    if (v == NULL) {
        return ZU_ERR_UNSUPPORTED;
    }
    if (!(v->flags & direction)) {
        return ZU_ERR_UNSUPPORTED;
    }
    *out = v;
    return ZU_OK;
}

/* A level the codec did not advertise is rejected here, once, rather than in
   every codec. ZU_LEVEL_DEFAULT always passes. */
static zu_status zu_int_check_level(const zu_codec_vtable *v, int32_t level)
{
    if (level == ZU_LEVEL_DEFAULT) {
        return ZU_OK;
    }
    /* All three zero means the codec has no level axis; only its default is
       acceptable, and only spelled as ZU_LEVEL_DEFAULT or that value. */
    if (v->level_min == 0 && v->level_max == 0 && v->level_default == 0) {
        return (level == 0) ? ZU_OK : ZU_ERR_INVALID_ARGUMENT;
    }
    if (level < v->level_min || level > v->level_max) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    return ZU_OK;
}

/* -- encoder ------------------------------------------------------------- */

/* Copies an opts struct the caller may have compiled against an older,
   shorter header: take only the bytes they actually have, zero-fill the
   rest, and stamp our own struct_size on the stored copy. A plain
   `*dst = *src` reads sizeof(current) bytes past the end of a shorter
   caller struct, which is what made relaxing the size check unsafe before.

   The normalised copy is also what gets handed to the codec, so a codec
   never sees a short struct either. */
static void zu_int_copy_opts(void *dst, size_t dst_size,
                             const void *src, uint32_t src_size)
{
    size_t n = ((size_t) src_size < dst_size) ? (size_t) src_size : dst_size;
    memset(dst, 0, dst_size);
    memcpy(dst, src, n);
    ((uint32_t *) dst)[0] = (uint32_t) dst_size;   /* struct_size is first */
}

zu_status zu_encoder_new(zu_encoder **out, const zu_encoder_opts *opts)
{
    if (out == NULL || opts == NULL) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    *out = NULL;
    if (opts->struct_size < ZU_ENCODER_OPTS_REQUIRED_SIZE) {
        return ZU_ERR_INVALID_ARGUMENT;
    }

    const zu_codec_vtable *v = NULL;
    zu_status st = zu_int_resolve(opts->codec, ZU_CAN_ENCODE, &v);
    if (st != ZU_OK) {
        return st;
    }
    st = zu_int_check_level(v, opts->level);
    if (st != ZU_OK) {
        return st;
    }

    zu_encoder *e = calloc(1, sizeof(*e));
    if (e == NULL) {
        return ZU_ERR_MEMORY;
    }
    e->vtable = v;
    zu_int_copy_opts(&e->opts, sizeof(e->opts), opts, opts->struct_size);

    st = v->encoder_new(&e->state, &e->opts);
    if (st != ZU_OK) {
        free(e);
        return st;
    }
    *out = e;
    return ZU_OK;
}

/* The order of the checks is the contract (design 9). A failed stream
   answers with its failure before anything else is looked at, so "every
   later call returns the same error" holds whatever the call passes, a
   NULL buffer included. A call refused after that -- a bad buffer or flush,
   ZU_FLUSH on a codec that cannot flush, ZU_RUN after ZU_FINISH, input to
   an ended stream -- is the caller's mistake caught before the stream saw
   it: it is not recorded, and the stream carries on as if the call had not
   been made. Only what the codec or the core's limits say about the stream
   itself is recorded as its failure. */
zu_status zu_encoder_process(zu_encoder *e, zu_buffer *buf, zu_flush flush)
{
    if (e == NULL) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    if (e->failed != ZU_OK) {
        return e->failed;
    }
    zu_status st = zu_int_check_buffer(buf);
    if (st != ZU_OK) {
        return st;
    }
    st = zu_int_check_flush(flush);
    if (st != ZU_OK) {
        return st;
    }
    if (e->finished) {
        /* Feeding a terminated stream is a caller bug, not a data error:
           the stream already written is complete and valid. */
        return (buf->src_pos < buf->src_size)
             ? ZU_ERR_INVALID_ARGUMENT : ZU_STREAM_END;
    }
    if (e->finishing && flush != ZU_FINISH) {
        /* ZU_FINISH said no more input follows. Left to the codecs, a later
           ZU_RUN was miniz's "invalid data", liblz4 closing the frame and
           dropping the new input, and libzstd quietly reopening it. */
        return ZU_ERR_INVALID_ARGUMENT;
    }
    if (flush == ZU_FLUSH && !(e->vtable->flags & ZU_CAN_FLUSH)) {
        return ZU_ERR_UNSUPPORTED;
    }

    if (e->inject != ZU_OK) {
        st = e->inject;
        e->inject = ZU_OK;
    } else {
        st = e->vtable->encoder_process(e->state, buf, flush);
    }
    if (flush == ZU_FINISH) {
        e->finishing = 1;
    }
    if (st == ZU_STREAM_END) {
        e->finished = 1;
    }
    if (zu_int_is_error(st)) {
        e->failed = st;
    }
    return st;
}

zu_status zu_encoder_reset(zu_encoder *e, const zu_encoder_opts *opts)
{
    if (e == NULL) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    const zu_encoder_opts *given = (opts != NULL) ? opts : &e->opts;
    if (given->struct_size < ZU_ENCODER_OPTS_REQUIRED_SIZE) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    /* Normalise before reading anything but struct_size: `given` may be
       shorter than our struct. */
    zu_encoder_opts use;
    zu_int_copy_opts(&use, sizeof(use), given, given->struct_size);

    /* Reset re-parameterises one codec's stream; it does not switch codecs.
       Swapping codecs means a new handle, so the vtable stays fixed. */
    if (use.codec != e->opts.codec) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    zu_status st = zu_int_check_level(e->vtable, use.level);
    if (st != ZU_OK) {
        return st;
    }
    if (e->vtable->encoder_reset == NULL) {
        return ZU_ERR_UNSUPPORTED;
    }
    st = e->vtable->encoder_reset(e->state, &use);
    if (st != ZU_OK) {
        /* The codec may be half reset; nothing it holds can be trusted, so
           the handle fails with what it said, until a reset succeeds. */
        e->failed = zu_int_is_error(st) ? st : ZU_ERR_INTERNAL;
        return e->failed;
    }
    e->opts      = use;
    e->finished  = 0;
    e->finishing = 0;
    e->failed    = ZU_OK;
    e->inject    = ZU_OK;
    return ZU_OK;
}

void zu_encoder_free(zu_encoder *e)
{
    if (e == NULL) {
        return;             /* free(NULL) semantics: always safe */
    }
    if (e->vtable != NULL && e->vtable->encoder_free != NULL) {
        e->vtable->encoder_free(e->state);
    }
    free(e);
}

/* -- decoder ------------------------------------------------------------- */

/* ZU_DEC_EXPECTED_SIZE names a field the caller's struct must actually
   contain. zu_int_copy_opts() zero-fills whatever a short struct lacks, so
   without this check the flag on a struct compiled against the original
   header would silently mean "expected size 0" -- and every non-empty
   stream would then fail as invalid data instead of the call being
   rejected as the caller bug it is. */
static zu_status zu_int_check_dec_opts(const zu_decoder_opts *opts)
{
    if (opts->struct_size < ZU_DECODER_OPTS_REQUIRED_SIZE) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    if ((opts->flags & ZU_DEC_EXPECTED_SIZE) &&
        opts->struct_size < offsetof(zu_decoder_opts, expected_size) +
                            sizeof(uint64_t)) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    return ZU_OK;
}

zu_status zu_decoder_new(zu_decoder **out, const zu_decoder_opts *opts)
{
    if (out == NULL || opts == NULL) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    *out = NULL;
    if (zu_int_check_dec_opts(opts) != ZU_OK) {
        return ZU_ERR_INVALID_ARGUMENT;
    }

    const zu_codec_vtable *v = NULL;
    zu_status st = zu_int_resolve(opts->codec, ZU_CAN_DECODE, &v);
    if (st != ZU_OK) {
        return st;
    }

    zu_decoder *d = calloc(1, sizeof(*d));
    if (d == NULL) {
        return ZU_ERR_MEMORY;
    }
    d->vtable = v;
    zu_int_copy_opts(&d->opts, sizeof(d->opts), opts, opts->struct_size);

    st = v->decoder_new(&d->state, &d->opts);
    if (st != ZU_OK) {
        free(d);
        return st;
    }
    *out = d;
    return ZU_OK;
}

static zu_status zu_int_decoder_step(zu_decoder *d, zu_buffer *buf,
                                     zu_flush flush);

/* The checks run in the same order as the encoder's, for the same reason;
   see zu_encoder_process(). */
zu_status zu_decoder_process(zu_decoder *d, zu_buffer *buf, zu_flush flush)
{
    if (d == NULL) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    if (d->failed != ZU_OK) {
        return d->failed;
    }
    zu_status st = zu_int_check_buffer(buf);
    if (st != ZU_OK) {
        return st;
    }
    st = zu_int_check_flush(flush);
    if (st != ZU_OK) {
        return st;
    }
    if (d->finished) {
        /* Bytes after the end are the stream's business when the caller
           asked for them to be rejected: the message had trailing data,
           whichever call they arrived in, so it is a failure like the one
           zu_int_decoder_step() reports when they share a buffer with the
           end. Otherwise they are not consumed and the end stands. */
        if (buf->src_pos < buf->src_size &&
            (d->opts.flags & ZU_DEC_REJECT_TRAILING)) {
            d->failed = ZU_ERR_TRAILING;
            return ZU_ERR_TRAILING;
        }
        return ZU_STREAM_END;
    }
    if (d->finishing && flush != ZU_FINISH) {
        return ZU_ERR_INVALID_ARGUMENT;      /* see zu_encoder_process() */
    }
    if (flush == ZU_FLUSH && !(d->vtable->flags & ZU_CAN_FLUSH)) {
        return ZU_ERR_UNSUPPORTED;
    }

    st = zu_int_decoder_step(d, buf, flush);
    if (flush == ZU_FINISH) {
        d->finishing = 1;
    }
    if (zu_int_is_error(st)) {
        d->failed = st;
    }
    return st;
}

/* Enforces max_output by *shrinking the window the codec is given*, rather
   than by checking afterwards. A codec physically cannot write past the cap,
   so enforcement does not depend on the codec being well-behaved -- which is
   the whole point of putting limits in the driver.
 *
 * Every error this returns becomes the stream's failure in
 * zu_decoder_process(). That is what fixed #83: `finished` is set on
 * ZU_STREAM_END before the expected size and the trailing policy are
 * checked, so either failure used to be followed by ZU_STREAM_END on the
 * next call. */
static zu_status zu_int_decoder_step(zu_decoder *d, zu_buffer *buf,
                                     zu_flush flush)
{
    zu_status st;
    const size_t real_dst_size = buf->dst_size;
    size_t       allowance     = real_dst_size - buf->dst_pos;
    int          capped        = 0;

    /* The output ceiling: max_output, or the caller's expected size when
       that is the tighter of the two. They are one window because both are
       "no byte past this point", and differ only in what crossing it means:
       past max_output the *policy* refused the stream (ZU_ERR_OUTPUT_LIMIT),
       past the expected size the *data* disagrees with what the caller was
       told about it (ZU_ERR_INVALID_DATA). On a tie the expected size is
       the explanation, since the stream is wrong either way. */
    const int has_expected = (d->opts.flags & ZU_DEC_EXPECTED_SIZE) != 0;
    uint64_t  ceiling      = 0;
    int       has_ceiling  = 0;
    zu_status over_status  = ZU_ERR_OUTPUT_LIMIT;
    if (d->opts.max_output != 0) {
        ceiling     = d->opts.max_output;
        has_ceiling = 1;
    }
    if (has_expected && (!has_ceiling || d->opts.expected_size <= ceiling)) {
        ceiling     = d->opts.expected_size;
        has_ceiling = 1;
        over_status = ZU_ERR_INVALID_DATA;
    }

    if (has_ceiling) {
        /* Note that reaching the cap exactly is not itself an error: a
           stream whose output is exactly max_output bytes still needs one
           more call to observe ZU_FINISH and terminate. So the allowance is
           allowed to be 0 here, and it is the codec asking for *more* room
           that distinguishes "finished, exactly at the cap" from "would have
           exceeded the cap". */
        uint64_t remaining = (d->total_out < ceiling) ? ceiling - d->total_out : 0;
        if (remaining < (uint64_t) allowance) {
            allowance = (size_t) remaining;
            capped    = 1;
            buf->dst_size = buf->dst_pos + allowance;
        }
    }

    const size_t before_in  = buf->src_pos;
    const size_t before_out = buf->dst_pos;

    if (d->inject != ZU_OK) {
        st = d->inject;
        d->inject = ZU_OK;
    } else {
        st = d->vtable->decoder_process(d->state, buf, flush);
    }

    const size_t used_in  = buf->src_pos - before_in;
    const size_t produced = buf->dst_pos - before_out;

    if (capped) {
        buf->dst_size = real_dst_size;     /* restore the caller's view */
    }

    d->total_in  += (uint64_t) used_in;
    d->total_out += (uint64_t) produced;

    /* Ratio is a policy check, not a memory bound -- max_output already
       bounds memory -- so it is checked after the fact. It is off by
       default because legitimately compressible data routinely exceeds any
       safe-looking threshold (design 20).
     *
     * It comes before the end-of-stream policies below (trailing bytes,
     * an expected size missed in either direction), before this core's own
     * max_output refusal, and replaces a codec's own error, because a ratio
     * breach is decided by output produced before any of them: a decode
     * split into small output windows meets the breach on an earlier call
     * and reports it, so one window that held the whole stream used to
     * report the other error instead -- the same bytes, two classes,
     * depending on the window (design 22). An output limit the codec
     * itself reports still wins: it comes with no output to judge. */
    if (st != ZU_ERR_OUTPUT_LIMIT && d->opts.max_ratio != 0 && d->total_out > 0) {
        uint64_t allowed;
        if (d->total_in == 0) {
            allowed = 0;                   /* output from no input at all */
        } else if (d->total_in > UINT64_MAX / d->opts.max_ratio) {
            allowed = UINT64_MAX;          /* cannot overflow into a pass */
        } else {
            allowed = d->total_in * d->opts.max_ratio;
        }
        if (d->total_out > allowed) {
            return ZU_ERR_RATIO_LIMIT;
        }
    }

    if (st == ZU_STREAM_END) {
        d->finished = 1;
        /* A stream that ends short of the size the caller was promised is
           as wrong as one that runs past it. Checked before the trailing
           policy: a short body followed by junk is a short body. */
        if (has_expected && d->total_out != d->opts.expected_size) {
            return ZU_ERR_INVALID_DATA;
        }
        /* src_pos now reports exactly what the stream consumed, which is
           what lets a caller tell "stream complete" from "stream complete,
           junk follows" (design 17). Whether junk is an error is policy,
           and policy lives in the options, not in the codec. */
        if (buf->src_pos < buf->src_size &&
            (d->opts.flags & ZU_DEC_REJECT_TRAILING)) {
            return ZU_ERR_TRAILING;
        }
    }

    /* The codec filled our shrunken window and still wants room: it is the
       cap, not the caller's buffer, that stopped it. */
    if (capped && st == ZU_NEED_OUTPUT && produced == allowance) {
        return over_status;
    }
    /* Input left over with the allowance spent is the same situation seen
       from the other side, for codecs that report NEED_INPUT rather than
       NEED_OUTPUT when they stall. */
    if (capped && allowance == 0 && st != ZU_STREAM_END &&
        buf->src_pos < buf->src_size) {
        return over_status;
    }
    if (d->opts.max_output != 0 && d->total_out > d->opts.max_output) {
        return ZU_ERR_OUTPUT_LIMIT;        /* belt and braces */
    }
    if (has_expected && d->total_out > d->opts.expected_size) {
        return ZU_ERR_INVALID_DATA;        /* likewise */
    }

    return st;
}

zu_status zu_decoder_reset(zu_decoder *d, const zu_decoder_opts *opts)
{
    if (d == NULL) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    const zu_decoder_opts *given = (opts != NULL) ? opts : &d->opts;
    if (zu_int_check_dec_opts(given) != ZU_OK) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    zu_decoder_opts use;
    zu_int_copy_opts(&use, sizeof(use), given, given->struct_size);

    if (use.codec != d->opts.codec) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    if (d->vtable->decoder_reset == NULL) {
        return ZU_ERR_UNSUPPORTED;
    }
    zu_status st = d->vtable->decoder_reset(d->state, &use);
    if (st != ZU_OK) {
        /* As for the encoder: a half-reset codec fails the handle. */
        d->failed = zu_int_is_error(st) ? st : ZU_ERR_INTERNAL;
        return d->failed;
    }
    d->opts      = use;
    d->finished  = 0;
    d->finishing = 0;
    d->failed    = ZU_OK;
    d->inject    = ZU_OK;
    /* Counters are per-stream, so a reset stream starts a fresh budget.
       Carrying them over would make the second message on a connection fail
       a limit the first one had already spent. */
    d->total_in  = 0;
    d->total_out = 0;
    return ZU_OK;
}

void zu_decoder_free(zu_decoder *d)
{
    if (d == NULL) {
        return;
    }
    if (d->vtable != NULL && d->vtable->decoder_free != NULL) {
        d->vtable->decoder_free(d->state);
    }
    free(d);
}

/* -- test seam ----------------------------------------------------------- */

/* The next process() call on this handle that reaches the codec gets `st`
   back in place of the codec's answer, without the codec running.
 *
 * It exists because an encoder error is otherwise unreachable: no input
 * makes a built-in encoder fail, only an allocation failure or a codec
 * bug. The post-error contract (design 9) is the core's, not the codec's,
 * so the injected status enters exactly where a codec's own would -- after
 * every argument check, before the limits and the bookkeeping -- and what
 * the tests then observe is the core's handling of a codec failure.
 * Internal, hidden, and reachable only from zukomp_test.c and fuzz/. */
void zu_int_encoder_inject(zu_encoder *e, zu_status st)
{
    if (e != NULL) {
        e->inject = st;
    }
}

void zu_int_decoder_inject(zu_decoder *d, zu_status st)
{
    if (d != NULL) {
        d->inject = st;
    }
}

#ifndef ZU_INT_ARCHIVE
/* zu_internal.h: what zu_int_snappy_largest_request() reads through. */
const void *zu_int_decoder_state(const zu_decoder *d,
                                 const zu_codec_vtable **vtable)
{
    if (vtable != NULL) {
        *vtable = (d != NULL) ? d->vtable : NULL;
    }
    return (d != NULL) ? d->state : NULL;
}
#endif

/* -- one-shot ------------------------------------------------------------ */

zu_status zu_compress_bound(zu_codec codec, int32_t level, size_t n, size_t *out)
{
    if (out == NULL) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    const zu_codec_vtable *v = NULL;
    zu_status st = zu_int_resolve(codec, ZU_CAN_ENCODE, &v);
    if (st != ZU_OK) {
        return st;
    }
    st = zu_int_check_level(v, level);
    if (st != ZU_OK) {
        return st;
    }
    if (v->bound == NULL) {
        return ZU_ERR_UNSUPPORTED;
    }
    return v->bound(level, n, out);
}

/* One process() call in a loop against a fixed caller buffer. Sharing the
   driver rather than reaching into the codec means the one-shot path
   inherits the limits and the argument checking, exactly like the
   streaming path -- there is no shortcut that skips them. */
static zu_status zu_int_one_shot(int encode, const void *opts,
                                 const uint8_t *src, size_t n,
                                 uint8_t *dst, size_t cap, size_t *written)
{
    if (written == NULL || (src == NULL && n != 0) || (dst == NULL && cap != 0)) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    *written = 0;

    zu_encoder *enc = NULL;
    zu_decoder *dec = NULL;
    zu_status st = encode
        ? zu_encoder_new(&enc, (const zu_encoder_opts *) opts)
        : zu_decoder_new(&dec, (const zu_decoder_opts *) opts);
    if (st != ZU_OK) {
        return st;
    }

    zu_buffer buf;
    memset(&buf, 0, sizeof(buf));
    buf.src = src; buf.src_size = n;
    buf.dst = dst; buf.dst_size = cap;

    for (;;) {
        const size_t before_out = buf.dst_pos;
        const size_t before_in  = buf.src_pos;

        st = encode ? zu_encoder_process(enc, &buf, ZU_FINISH)
                    : zu_decoder_process(dec, &buf, ZU_FINISH);

        if (st == ZU_STREAM_END) {
            /* An encoder offered all n bytes at ZU_FINISH has to have taken
               them all. One that ended its stream early has written a valid
               stream of a prefix -- what the DEFLATE family did past 2^31 - 1
               bytes (#73) -- and nothing downstream could tell. A decoder may
               stop early: what follows is trailing data, which its options
               decide. */
            st = (encode && buf.src_pos != buf.src_size) ? ZU_ERR_INTERNAL
                                                         : ZU_OK;
            break;
        }
        if (st != ZU_OK && st != ZU_NEED_INPUT && st != ZU_NEED_OUTPUT) {
            break;
        }
        if (st == ZU_NEED_OUTPUT && buf.dst_pos == buf.dst_size) {
            /* The caller's buffer is full and the stream is not finished.
               Nothing here allocates, so this is the answer, not a retry. */
            st = ZU_ERR_OUTPUT_LIMIT;
            break;
        }
        if (buf.dst_pos == before_out && buf.src_pos == before_in) {
            st = ZU_ERR_INTERNAL;      /* no progress; refuse to spin */
            break;
        }
    }

    *written = buf.dst_pos;
    zu_encoder_free(enc);
    zu_decoder_free(dec);
    return st;
}

zu_status zu_compress_one(const zu_encoder_opts *opts,
                          const uint8_t *src, size_t n,
                          uint8_t *dst, size_t cap, size_t *written)
{
    return zu_int_one_shot(1, opts, src, n, dst, cap, written);
}

zu_status zu_decompress_one(const zu_decoder_opts *opts,
                            const uint8_t *src, size_t n,
                            uint8_t *dst, size_t cap, size_t *written)
{
    return zu_int_one_shot(0, opts, src, n, dst, cap, written);
}
