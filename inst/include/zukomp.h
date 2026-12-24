/* zukomp -- a codec registry with a uniform byte-in/byte-out API.
 *
 * This is the public C ABI. It compiles standalone as C99 against only
 * <stddef.h> and <stdint.h>: it must mention neither R nor any vendored
 * codec, and no codec-specific vocabulary may appear in a public name.
 * R-specific resolution lives in zukomp-r.h.
 *
 * Copyright (c) 2026 zukomp authors. MIT licensed; see LICENSE.
 */
#ifndef ZUKOMP_H
#define ZUKOMP_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Bumped only when an existing declaration changes meaning. Adding a codec
   is not an ABI change: codecs are discovered at runtime through the
   registry, so a new codec appends nothing to this header. */
#define ZUKOMP_ABI_VERSION 1

/* -- status ------------------------------------------------------------- */

/* ZU_OK is 0 and no negative value is ever returned, so `if (st)` reliably
   means "not plain success". The first four are progress reports, not
   failures; everything from ZU_ERR_INVALID_ARGUMENT on is an error. */
typedef enum {
    ZU_OK = 0,
    ZU_NEED_INPUT,          /* progress possible with more input */
    ZU_NEED_OUTPUT,         /* progress possible with more output room */
    ZU_STREAM_END,

    ZU_ERR_INVALID_ARGUMENT,
    ZU_ERR_UNSUPPORTED,     /* codec not compiled in / not registered */
    ZU_ERR_INVALID_DATA,
    ZU_ERR_TRUNCATED,
    ZU_ERR_CHECKSUM,
    ZU_ERR_TRAILING,
    ZU_ERR_MEMORY,
    ZU_ERR_OUTPUT_LIMIT,
    ZU_ERR_RATIO_LIMIT,
    ZU_ERR_INTERNAL
} zu_status;

/* -- codec identity ----------------------------------------------------- */

/* Wrapper variants are distinct codec identities, not a format argument on a
   shared algorithm: one axis, one enum. Values are permanent. A codec that
   is not compiled in keeps its number and reports unavailable. */
typedef enum {
    ZU_CODEC_NONE         = 0,   /* invalid / unknown */
    ZU_CODEC_IDENTITY     = 1,
    ZU_CODEC_DEFLATE_RAW  = 2,
    ZU_CODEC_ZLIB         = 3,
    ZU_CODEC_GZIP         = 4,
    /* 5..15 reserved: DEFLATE family */
    ZU_CODEC_BROTLI       = 16,
    ZU_CODEC_ZSTD         = 17,
    ZU_CODEC_LZ4_FRAME    = 18,
    ZU_CODEC_LZ4_BLOCK    = 19,
    ZU_CODEC_SNAPPY_FRAME = 20,
    ZU_CODEC_SNAPPY_RAW   = 21,
    /* 22..1023 reserved for zukomp */
    ZU_CODEC_VENDOR_BASE  = 1024 /* third-party registrations start here */
} zu_codec;

/* -- buffers ------------------------------------------------------------ */

/* Cursor semantics, stated so they cannot be misread: the callee advances
   src_pos and dst_pos and never touches the other fields; the caller
   preserves both across calls and resets them only when it swaps a buffer.
   Counts are therefore cumulative for the life of the buffer, not per-call. */
typedef struct {
    const uint8_t *src;
    size_t         src_size;
    size_t         src_pos;
    uint8_t       *dst;
    size_t         dst_size;
    size_t         dst_pos;
} zu_buffer;

/* ZU_FLUSH exists because a boolean "finish" cannot express "put the bytes
   on the wire now", which a streaming request body needs. Codecs that cannot
   flush return ZU_ERR_UNSUPPORTED for it and do not advertise ZU_CAN_FLUSH. */
typedef enum {
    ZU_RUN    = 0,   /* consume what you can, buffer the rest */
    ZU_FLUSH  = 1,   /* emit everything buffered so far, stream continues */
    ZU_FINISH = 2    /* no more input follows; terminate the stream */
} zu_flush;

/* -- options ------------------------------------------------------------ */

/* Levels are codec-native and validated against the codec's advertised
   range; no cross-codec numeric equivalence is claimed. ZU_LEVEL_DEFAULT
   means "this codec's default" and is the normal case. */
#define ZU_LEVEL_DEFAULT INT32_MIN

/* Decoder option flags. */
#define ZU_DEC_REJECT_TRAILING  0x00000001u  /* error on bytes after the stream */
#define ZU_DEC_CONCAT_MEMBERS   0x00000002u  /* continue into a following member;
                                                without it the stream ends after
                                                the first gzip member or the
                                                first zstd or LZ4 frame that is
                                                not a skippable one */
#define ZU_DEC_EXPECTED_SIZE    0x00000004u  /* expected_size below is set */

/* The leading struct_size is what lets a consumer built against v1 keep
   working when v2 appends fields: set it to sizeof(the struct) as you
   compiled it, and the callee reads only what both sides agree exists. */
typedef struct {
    uint32_t struct_size;
    zu_codec codec;
    int32_t  level;
    uint32_t flags;
} zu_encoder_opts;

typedef struct {
    uint32_t struct_size;
    zu_codec codec;
    uint64_t max_output;   /* 0 = unlimited */
    /* 0 = unlimited. Checked after every zu_decoder_process() call against
       the bytes decoded and consumed so far, so it bounds expansion while
       decoding, not only the final ratio: a stream with a highly
       compressible prefix can be refused although its overall ratio is
       under the limit, depending on how much input each call takes. */
    uint32_t max_ratio;
    uint32_t flags;

    /* Appended after the initial release; read only when struct_size covers
       it AND flags has ZU_DEC_EXPECTED_SIZE. The exact number of bytes the
       stream decodes to, when the caller knows it from outside the stream:
       an Arrow IPC body's length prefix, a Parquet page header. The flag
       rather than a sentinel value, because 0 is a real size (an empty
       payload) and an older caller's struct is zero-filled past its end.
     *
     * The core enforces it for every codec, like max_output: output beyond
     * it, or a stream that ends short of it, is ZU_ERR_INVALID_DATA. Where
     * max_output is also set and smaller, max_output binds and exceeding it
     * is ZU_ERR_OUTPUT_LIMIT as usual. It is not a hint a codec may ignore,
     * and it never relaxes max_output.
     *
     * lz4-block needs it: an LZ4 block carries no length of its own, so
     * with the flag the decoder writes exactly expected_size bytes in one
     * pass, and without it the decoder has to search for the size under
     * max_output (see design section 11). */
    uint64_t expected_size;
} zu_decoder_opts;

/* Bytes of each opts struct the core requires. Anything appended past these
   is optional and read only when the caller's struct_size covers it, which
   is what makes the promise above true rather than merely intended: a
   check for the full current sizeof would turn every appended field into a
   breaking change for consumers compiled against an older header, the one
   outcome struct_size exists to prevent. Same rule as
   ZU_VTABLE_REQUIRED_SIZE. */
#define ZU_ENCODER_OPTS_REQUIRED_SIZE \
    (offsetof(zu_encoder_opts, flags) + sizeof(uint32_t))
#define ZU_DECODER_OPTS_REQUIRED_SIZE \
    (offsetof(zu_decoder_opts, flags) + sizeof(uint32_t))

/* -- capability description --------------------------------------------- */

/* Codec capability flags, as reported in zu_codec_info.flags. */
#define ZU_CAN_ENCODE  0x00000001u
#define ZU_CAN_DECODE  0x00000002u
#define ZU_CAN_FLUSH   0x00000004u

/* Read-only projection of a codec's vtable, and the C-level source of
   everything the R-side capability table reports. level_* are 0 for a codec
   that has no levels; check the codec's flags rather than inferring. */
typedef struct {
    uint32_t    struct_size;
    zu_codec    codec;
    const char *name;
    const char *content_encoding;  /* NULL if not an HTTP content-coding */
    const char *source;            /* package that registered it */
    int32_t     level_min;
    int32_t     level_max;
    int32_t     level_default;
    uint32_t    flags;
    int         detectable;

    /* Appended after the initial release; present only when struct_size
       covers them. See zu_codec_vtable for what they mean and why the
       endpoints of the accepted range are not the answer. Both equal
       level_default for a codec that does not advertise them. */
    int32_t     level_fast;
    int32_t     level_best;
} zu_codec_info;

/* -- opaque stream handles ---------------------------------------------- */

/* Deliberately not "inflater"/"deflater": that is DEFLATE vocabulary in a
   codec-neutral header. */
typedef struct zu_encoder zu_encoder;
typedef struct zu_decoder zu_decoder;

/* -- codec vtable ------------------------------------------------------- */

/* What a codec implementation supplies to the registry. A codec is an enum
   value behind one of these, discovered at runtime, which is why adding a
   codec is not an ABI change.
 *
 * EXPERIMENTAL in ABI 1 (zukomp 0.1.0), together with zu_register_codec():
 * outside the ABI stability promise that covers the rest of this header.
 * No satellite codec package exists yet, so the registration surface has
 * never met a real one, and the field set may change when it does -- in a
 * minor release, without an ABI bump. Discovery, the encoder and decoder
 * quartets and the one-shot functions are stable. See design section 22,
 * decision 17.
 *
 * Note what is NOT here: max_output and max_ratio. Limits are enforced by
 * the core stream driver, which sees every byte through the zu_buffer
 * cursors. A codec cannot forget to enforce them, cannot enforce them
 * inconsistently, and a third-party codec inherits the protection for free.
 *
 * The `st` void* is the codec's own stream state, created by *_new and
 * released by *_free. The core never inspects it.
 */
typedef struct {
    uint32_t     struct_size;
    uint32_t     codec;              /* zu_codec, or >= ZU_CODEC_VENDOR_BASE */
    const char  *name;
    const char  *content_encoding;   /* NULL if not an HTTP content-coding */
    const char  *source;             /* registering package name */

    int32_t      level_min;
    int32_t      level_max;
    int32_t      level_default;      /* all three 0 => codec has no levels */
    uint32_t     flags;              /* ZU_CAN_ENCODE | ZU_CAN_DECODE | ZU_CAN_FLUSH */

    const uint8_t *magic;            /* NULL if not sniffable by constant */
    size_t         magic_len;
    size_t         magic_offset;
    int          (*sniff)(const uint8_t *buf, size_t n);  /* optional predicate */

    zu_status (*encoder_new)(void **st, const zu_encoder_opts *opts);
    zu_status (*encoder_process)(void *st, zu_buffer *buf, zu_flush flush);
    zu_status (*encoder_reset)(void *st, const zu_encoder_opts *opts);
    void      (*encoder_free)(void *st);

    zu_status (*decoder_new)(void **st, const zu_decoder_opts *opts);
    zu_status (*decoder_process)(void *st, zu_buffer *buf, zu_flush flush);
    zu_status (*decoder_reset)(void *st, const zu_decoder_opts *opts);
    void      (*decoder_free)(void *st);

    zu_status (*bound)(int32_t level, size_t n, size_t *out);

    /* -- optional, appended after the initial release ------------------- *
     *
     * Everything above this line is required: the core dereferences it, so
     * a vtable that stops short of `bound` is rejected. Everything below is
     * read only when struct_size covers it, which is what lets the struct
     * grow without an ABI bump (design 15).
     *
     * The levels the abstract names "fast" and "best" resolve to. Both 0
     * means not advertised, and both then fall back to level_default.
     *
     * These exist because [level_min, level_max] is the range of *accepted*
     * integers, which is not the same question. For the DEFLATE family
     * level 0 is stored blocks -- the fastest level, and not compression at
     * all, so resolving "fast" to level_min would hand back output larger
     * than the input. For LZ4 the level is an acceleration factor where
     * higher means faster, so "fast" is at level_max and the mapping is
     * inverted outright. Only the codec knows; the core must not guess, and
     * guessing zlib's convention is exactly the "DEFLATE is special"
     * mistake this registry exists to avoid. */
    int32_t      level_fast;
    int32_t      level_best;
} zu_codec_vtable;

/* Bytes of zu_codec_vtable the core requires. A vtable at least this large
   is usable; fields beyond it are optional and defaulted when absent. */
#define ZU_VTABLE_REQUIRED_SIZE \
    (offsetof(zu_codec_vtable, bound) + sizeof(zu_status (*)(int32_t, size_t, size_t *)))

/* -- functions ---------------------------------------------------------- */

/* Threads. Every function declared below except zu_register_codec() -- and
 * so every function a consumer reaches through zukomp_api_v1 -- may be
 * called from any thread, R's main thread or not (design section 19):
 *
 *   - It calls no R API: no Rf_error(), no R_alloc(), no PROTECT, no
 *     warning, no R_CheckUserInterrupt(). It allocates with malloc.
 *   - It returns a zu_status (or a plain value) and never unwinds: no
 *     longjmp and no abort, whatever the input.
 *   - It may run concurrently with any of the others, on as many threads
 *     as the caller likes, provided each zu_encoder and zu_decoder is used
 *     by one thread at a time. A stream may move between threads with the
 *     caller's own synchronisation; two threads must never use one at
 *     once. Nothing is shared between distinct streams: each holds its own
 *     codec context, and the registry is only read.
 *
 * The one-shot functions create and free a stream of their own per call. A
 * caller decoding many buffers on a thread can keep one decoder per thread
 * instead, and zu_decoder_reset() it per buffer, expected_size included.
 *
 * zu_register_codec() is the exception, as it says below: load time only,
 * from R_init_<pkg>, before any stream exists. Resolving the table is R
 * API too: zukomp_api() in zukomp-r.h runs on R's main thread, and the
 * pointer it returns is then usable from any thread for the session. */

/* The ABI version this library implements. A consumer requires it to equal
   the ZUKOMP_ABI_VERSION it was compiled with: the version changes only on
   a break. Appended fields are detected through struct_size instead. */
uint32_t zu_abi_version(void);

/* -- registry ----------------------------------------------------------- */

/* Name of a codec, e.g. "gzip", to its identity. Returns ZU_CODEC_NONE for
   a name this build has never heard of. A name that is known but whose
   implementation is absent still resolves: use zu_codec_available() to tell
   "no such codec" from "that codec is not installed". */
zu_codec zu_codec_lookup(const char *name);

/* HTTP content-coding token, case-insensitively, to codec identity.
   "deflate" resolves to ZU_CODEC_ZLIB; the retry-as-raw policy for servers
   that actually send headerless DEFLATE belongs to the HTTP client. */
zu_codec zu_codec_from_content_encoding(const char *token);

/* Non-zero when an implementation for this codec is registered. */
int zu_codec_available(zu_codec codec);

/* Fills *out with the codec's capability description. Returns
   ZU_ERR_UNSUPPORTED when the codec is not registered. Set
   out->struct_size to sizeof(zu_codec_info) before calling. */
zu_status zu_codec_get_info(zu_codec codec, zu_codec_info *out);

/* Identifies the codec that produced `buf`, from its leading bytes.
 *
 * Fixed magic is tested first, longest first; predicate sniffers last,
 * because a predicate accepts arbitrary bytes far too readily. Returns
 * ZU_ERR_UNSUPPORTED when nothing matches, and never guesses a headerless
 * format: raw DEFLATE, raw LZ4, raw Snappy and brotli have nothing to
 * detect, so they must be named. Exposed separately from decoding so a
 * caller can identify a stream without committing to decode it. */
zu_status zu_sniff(const uint8_t *buf, size_t n, zu_codec *out);

/* Writes the identities of every registered codec into out[0..cap), and the
   count into *n_out. Pass out = NULL to learn the count first. Returns
   ZU_ERR_INVALID_ARGUMENT if cap is too small for the full list. */
zu_status zu_codec_list(zu_codec *out, size_t cap, size_t *n_out);

/* -- streaming ---------------------------------------------------------- *
 *
 * The handle lifecycle, the same for every codec because the core enforces
 * it (design section 9, decision 28):
 *
 *   - A failure is sticky. Once process() returns an error the stream
 *     produced -- the codec's, a limit, the expected size, trailing bytes --
 *     every later process() returns the same status and moves neither
 *     cursor, until a reset succeeds. A stream must be reset or freed after
 *     an error; the output the failing call wrote is not to be used.
 *   - A call refused before the stream sees it changes nothing: a NULL or
 *     inconsistent buffer, ZU_FLUSH on a codec without ZU_CAN_FLUSH, ZU_RUN
 *     or ZU_FLUSH after a call that passed ZU_FINISH, input to an encoder
 *     that has ended. The stream carries on.
 *   - ZU_FINISH is final: every later call passes it too, presenting any
 *     input an earlier call left unconsumed.
 *   - After ZU_STREAM_END an empty call returns ZU_STREAM_END again. Input
 *     to an ended decoder is not consumed: ZU_ERR_TRAILING, a failure, under
 *     ZU_DEC_REJECT_TRAILING, and ZU_STREAM_END otherwise.
 *   - Reset returns a failed, ended or part-way handle to a fresh stream.
 *     Free is safe in every state and on NULL.
 *
 * A decoder's src_pos counts exactly the bytes of the stream, except under
 * ZU_DEC_CONCAT_MEMBERS when the next member's or frame's magic straddles a
 * buffer boundary: then up to its length less one byte may be counted that
 * a later buffer shows is not a magic (decision 29). Decode without the
 * flag when the exact end matters. */

/* Creates a stream. *out is set only on ZU_OK. opts->struct_size must be
   sizeof(*opts) as the caller compiled it. */
zu_status zu_encoder_new(zu_encoder **out, const zu_encoder_opts *opts);

/* Makes what progress it can between the cursors in *buf, advancing
   buf->src_pos and buf->dst_pos and touching nothing else.
 *
 * Returns ZU_NEED_INPUT when it could use more input, ZU_NEED_OUTPUT when
 * output space ran out with input still pending, and ZU_STREAM_END once a
 * ZU_FINISH stream has been terminated. A ZU_FLUSH is finished when it
 * returns ZU_NEED_INPUT: every byte so far is on the wire. A caller loops
 * until ZU_STREAM_END or an error, refilling or draining as the status
 * directs. */
zu_status zu_encoder_process(zu_encoder *e, zu_buffer *buf, zu_flush flush);

/* Returns the stream to its initial state, optionally under new options,
   without freeing and reallocating. A keep-alive HTTP client wants one
   stream per connection, not one per message. */
zu_status zu_encoder_reset(zu_encoder *e, const zu_encoder_opts *opts);

void zu_encoder_free(zu_encoder *e);

zu_status zu_decoder_new(zu_decoder **out, const zu_decoder_opts *opts);
zu_status zu_decoder_process(zu_decoder *d, zu_buffer *buf, zu_flush flush);
zu_status zu_decoder_reset(zu_decoder *d, const zu_decoder_opts *opts);
void      zu_decoder_free(zu_decoder *d);

/* -- one-shot ----------------------------------------------------------- */

/* Upper bound on the compressed size of `n` bytes, so a caller can size a
   buffer once instead of driving a growth loop. Worst case is
   incompressible input, which DEFLATE stores with per-block overhead. */
zu_status zu_compress_bound(zu_codec codec, int32_t level, size_t n, size_t *out);

/* Compress or decompress in a single call into a caller-owned buffer.
 *
 * These exist so a consumer with a small, complete payload -- an HTTP
 * client gzipping a 200-byte request body -- does not have to drive a
 * streaming loop to do it. They allocate no output: if `cap` is too small
 * they return ZU_ERR_OUTPUT_LIMIT and *written says how far they got. */
zu_status zu_compress_one(const zu_encoder_opts *opts,
                          const uint8_t *src, size_t n,
                          uint8_t *dst, size_t cap, size_t *written);
zu_status zu_decompress_one(const zu_decoder_opts *opts,
                            const uint8_t *src, size_t n,
                            uint8_t *dst, size_t cap, size_t *written);

/* Registers a codec implementation. NOT thread-safe, and legal only during
   package initialisation, before any encoder or decoder exists: the
   registry is written here and only read everywhere else, which is what
   lets the functions above run on any thread. Registering
   an identity that is already registered is ZU_ERR_INVALID_ARGUMENT.
   The vtable must outlive the registry; static storage is expected.

   EXPERIMENTAL in ABI 1, like zu_codec_vtable above: outside the stability
   promise until a real satellite codec has used it. The core limits apply to
   a registered codec regardless -- that part is not experimental. */
zu_status zu_register_codec(const zu_codec_vtable *vtable);

/* A short, stable, English description of any status. Never returns NULL,
   and covers every enumerator; there is a test that asserts this. */
const char *zu_status_string(zu_status status);

/* -- the table ---------------------------------------------------------- */

/* The versioned function table.
 *
 * Its type lives here, not in zukomp-r.h, so that code handed a pointer to
 * the table needs only this header: a static archive, its C tests or its
 * fuzzers can name zukomp_api_v1 and call through it with no R headers on
 * the include path (#132). Resolving the table is another matter: that is
 * zukomp_api() in zukomp-r.h, R API, called on R's main thread (#133).
 *
 * abi_version and struct_size answer two different questions. The version
 * changes only when an existing declaration changes meaning (zukomp.h): a
 * break, which zukomp_get_api() refuses by serving only the exact version
 * asked for. Appending -- a table entry, an options field -- bumps nothing:
 * struct_size grows, a consumer compiled against the older header reads
 * the fields it knows, and one compiled against the newer header is
 * refused by zukomp_api() in zukomp-r.h if the zukomp it meets is older
 * than that and its table is smaller (design 15, decision 32). Adding a
 * *codec* appends nothing here -- codecs are discovered at runtime through
 * codec_available() and codec_list() -- which is why "add brotli later" is
 * a non-event for downstream packages. */
typedef struct {
    uint32_t abi_version;
    uint32_t struct_size;

    /* discovery */
    zu_codec    (*codec_lookup)(const char *name);
    zu_codec    (*codec_from_content_encoding)(const char *token);
    int         (*codec_available)(zu_codec codec);
    zu_status   (*codec_get_info)(zu_codec codec, zu_codec_info *out);
    zu_status   (*codec_list)(zu_codec *out, size_t cap, size_t *n_out);
    zu_status   (*sniff)(const uint8_t *buf, size_t n, zu_codec *out);

    /* streaming */
    zu_status   (*encoder_new)(zu_encoder **out, const zu_encoder_opts *opts);
    zu_status   (*encoder_process)(zu_encoder *e, zu_buffer *buf, zu_flush flush);
    zu_status   (*encoder_reset)(zu_encoder *e, const zu_encoder_opts *opts);
    void        (*encoder_free)(zu_encoder *e);

    zu_status   (*decoder_new)(zu_decoder **out, const zu_decoder_opts *opts);
    zu_status   (*decoder_process)(zu_decoder *d, zu_buffer *buf, zu_flush flush);
    zu_status   (*decoder_reset)(zu_decoder *d, const zu_decoder_opts *opts);
    void        (*decoder_free)(zu_decoder *d);

    /* one-shot */
    zu_status   (*compress_bound)(zu_codec codec, int32_t level, size_t n,
                                  size_t *out);
    zu_status   (*compress_one)(const zu_encoder_opts *opts,
                                const uint8_t *src, size_t n,
                                uint8_t *dst, size_t cap, size_t *written);
    zu_status   (*decompress_one)(const zu_decoder_opts *opts,
                                  const uint8_t *src, size_t n,
                                  uint8_t *dst, size_t cap, size_t *written);

    /* misc */
    const char *(*status_string)(zu_status status);
    uint32_t    (*abi)(void);
    /* Experimental in ABI 1: outside the stability promise, see
       zu_register_codec() above. */
    zu_status   (*register_codec)(const zu_codec_vtable *vtable);
} zukomp_api_v1;

/* The same table, with no R: zukomp's codecs as a static archive (#173).
 *
 * Defined in libzukomp.a only, not in zukomp's shared object, so calling it
 * means linking that archive: <zukomp>/lib${R_ARCH}/libzukomp.a, which a
 * consumer's ./configure resolves with system.file("lib", .Platform$r_arch,
 * package = "zukomp") and puts in PKG_LIBS. Including this header is all
 * else it takes -- no #define, no R, no Imports: entry, and zukomp need not
 * be installed when the consumer runs. See "Using zukomp from C" in
 * README.md.
 *
 * It never returns NULL. The table is const and complete: every codec
 * zukomp builds in is available through it from the first call, on any
 * thread, with no initialisation, and zukomp_api_v1's thread contract holds
 * as written. Its register_codec refuses every vtable with
 * ZU_ERR_UNSUPPORTED: the archive has no registry to write into, so a
 * satellite codec is for the shared object's table (design decision 36).
 *
 * Its abi_version and struct_size are those of the header it was compiled
 * with, which is this one: the header and the archive are installed
 * together, so there is nothing to negotiate.
 *
 * Byte for byte, its codecs produce what zukomp_api()'s do: the same sources
 * compiled a second time. The archive's copies of zstd, lz4 and snappy carry
 * renamed symbols (zukompv_), so it links into a shared object that has, or
 * sits beside, another copy of any of those three. Its symbols have hidden
 * visibility, except on Windows, where R exports from a .def file instead.
 *
 * miniz is the exception: it keeps its names, because miniz.h is installed
 * and a consumer calls mz_zip_* by name (design decision 36). So a consumer
 * of the archive gets the archive's miniz and must not link a second one.
 * The linker takes the first definition of a name it meets, with no error,
 * so another miniz in the same link can become the one the archive's
 * deflate-raw, zlib and gzip run: without zukomp's miniz patches (a match
 * reaching before the output, a table with no end-of-block code, reserved
 * codes, all accepted again) and without the byte-for-byte promise above. */
const zukomp_api_v1 *zukomp_static_api(void);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* ZUKOMP_H */
