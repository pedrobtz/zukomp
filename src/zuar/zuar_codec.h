/* The codecs from zukomp (roadmap Stage 6, design sections 2, 3 and 6, and
 * decision D6): a forward-only decoded stream over compressed bytes, which
 * the tar reader (zuar_tar.c) reads a gzip, zstd or lz4 tar through, and
 * the ZIP reader (zuar_zip.c) a method 93 (Zstandard) member.
 *
 * The decoders are zukomp's, reached through zuar_int_codec_api(): in
 * libzukomp.a the const, R-free table zukomp_static_api() returns
 * (pedrobtz/zukomp#173), no R and no registration (design D5); in zukomp.so
 * the table zukomp_get_api() registers (pedrobtz/zukomp#208). R-free like the rest of zuar/, so
 * ctest/ and the fuzz harnesses build it.
 *
 * The stream decodes on demand into the caller's buffer and holds no more
 * than one input buffer and the codec's own state, so a compressed tar of
 * any size is read in constant memory. It moves forward only; going back
 * means starting again from the first compressed byte (zuar_dstream_rewind).
 * Every byte it yields counts against its limits, so a bomb is refused as
 * it decodes, whichever reader asked. */
#ifndef ZUAR_CODEC_H
#define ZUAR_CODEC_H

#include <stddef.h>
#include <stdint.h>

#include "zuar_core.h"

/* An outer compression a tar may be wrapped in, detected by its magic
 * number at offset 0:
 *
 *   gzip  RFC 1952 2.3.1: ID1 ID2 = 1F 8B (CM, the method, is left to the
 *         decoder, which refuses anything but 8, DEFLATE);
 *   zstd  RFC 8878 3.1.1: the frame magic 0xFD2FB528, little-endian
 *         28 B5 2F FD;
 *   lz4   the LZ4 frame format (lz4_Frame_format.md, "General Structure"):
 *         0x184D2204, little-endian 04 22 4D 18.
 *
 * A stream that starts with a skippable frame (zstd and lz4 share them),
 * lz4's legacy frame (0x184C2102), bzip2, xz and compress are not
 * detected here: zuar_tar_compressed() names the last three, and the tar
 * reader refuses them as ZUAR_E_COMPRESSED. */
typedef enum {
    ZUAR_OUTER_NONE = 0,
    ZUAR_OUTER_GZIP = 1,
    ZUAR_OUTER_ZSTD = 2,
    ZUAR_OUTER_LZ4 = 3
} zuar_outer;

/* The outer compression buf[0..n) starts with, or ZUAR_OUTER_NONE. */
zuar_outer zuar_outer_detect(const unsigned char *buf, size_t n);

/* "gzip", "zstd", "lz4", or NULL for ZUAR_OUTER_NONE and anything else. */
const char *zuar_outer_name(zuar_outer outer);

/* The decoder of a method 93 ZIP member: one or more zstd frames. */
#define ZUAR_CODEC_ZIP_ZSTD 93

/* Reads exactly n bytes at offset ofs of the compressed input into dst:
 * ZUAR_OK, or the status the reader's own input reports (ZUAR_E_MALFORMED
 * for bytes it does not hold, ZUAR_E_READ for a failed read). */
typedef zuar_status (*zuar_read_fn)(void *ctx, uint64_t ofs,
                                    unsigned char *dst, size_t n);

/* The bounds a stream enforces on what it yields. */
typedef struct {
    /* At most this many bytes; past it the stream fails with cap_status.
     * 0 for no cap. */
    uint64_t cap;
    zuar_status cap_status;
    /* Bytes yielded over in_size at most this; past it the stream fails
     * with ZUAR_E_LIMIT_RATIO. 0 for no bound. */
    double max_ratio;
} zuar_dstream_bounds;

typedef struct zuar_dstream zuar_dstream;

/* A stream decoding the in_size compressed bytes at in_ofs.. of the input
 * read() reads, with the codec of outer (or ZUAR_CODEC_ZIP_ZSTD for a ZIP
 * member, which is zstd). Members (gzip) and frames (zstd, lz4) that
 * follow one another are one stream, their bytes concatenated, as gzip -d,
 * zstd -d and lz4 -d read them; bytes after the last that do not start
 * another are ZUAR_E_MALFORMED. ZUAR_E_NOMEM when an allocation fails,
 * ZUAR_E_UNSUPPORTED when zukomp has no such codec, ZUAR_E_ARG for an
 * argument out of range. *out is NULL unless the status is ZUAR_OK. */
zuar_status zuar_dstream_new(zuar_dstream **out, int codec,
                             zuar_read_fn read, void *ctx, uint64_t in_ofs,
                             uint64_t in_size,
                             const zuar_dstream_bounds *bounds);

/* Decodes up to n bytes into dst and sets *got to the count. *got < n only
 * when the stream has ended, whole: every member or frame decoded and its
 * checksum checked. A failure is sticky until zuar_dstream_rewind(), and
 * the bytes the failing call wrote are not to be used: ZUAR_E_MALFORMED
 * for corrupt, truncated or trailing data, ZUAR_E_CRC for a checksum the
 * data does not match (gzip's CRC-32, a zstd or lz4 content checksum), a
 * bound's status, ZUAR_E_NOMEM, or the input's own status. */
zuar_status zuar_dstream_read(zuar_dstream *d, unsigned char *dst, size_t n,
                              size_t *got);

/* Decodes and discards n bytes. Fewer before the end is ZUAR_E_MALFORMED. */
zuar_status zuar_dstream_skip(zuar_dstream *d, uint64_t n);

/* Back to the first compressed byte, as new, the failure cleared. */
zuar_status zuar_dstream_rewind(zuar_dstream *d);

/* Bytes yielded since the start (or the last rewind). */
uint64_t zuar_dstream_tell(const zuar_dstream *d);

/* Frees the stream. NULL is a no-op. */
void zuar_dstream_free(zuar_dstream *d);

/* Decodes the first cap bytes, or fewer if the stream ends or fails
 * first, of the compressed input of outer at mem[0..len) when path is
 * NULL, or in the file at path, into buf; *got is the count. For format
 * detection (zuar_detect_input()), so a corrupt stream is not an error
 * here: a stream that fails before cap bytes, or a codec zukomp lacks,
 * gives *got 0 and ZUAR_OK. ZUAR_E_OPEN, ZUAR_E_READ and ZUAR_E_NOMEM are
 * errors. */
zuar_status zuar_outer_head(zuar_outer outer, const unsigned char *mem,
                            size_t len, const char *path, unsigned char *buf,
                            size_t cap, size_t *got);

#endif
