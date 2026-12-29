/* See zuar_codec.h. No R headers: this file builds into ctest/zuar/ and the
 * fuzz harnesses as it is. zukomp.h comes from inst/include, and the codec
 * table from zuar_int_codec_api(), below. */
#if !defined(_WIN32)
/* fseeko() and ftello(), with a 64-bit off_t on 32-bit Linux. */
#define _FILE_OFFSET_BITS 64
#define _POSIX_C_SOURCE 200809L
#endif

#include "zuar_codec.h"
#include "zuar_fs.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <zukomp.h>

/* The codec table this object decodes through, defined once per build so
 * that the same object serves both (pedrobtz/zukomp#208): in libzukomp.a by
 * archive/zukomp_static.c, as zukomp_static_api()'s const table, and in
 * zukomp.so by zukomp_api.c, as the table zukomp_get_api() registers, so
 * archive_read() decodes with the codecs komp_decompress() uses. Declared
 * here and in zu_internal.h, which those two include. */
const zukomp_api_v1 *zuar_int_codec_api(void);

#if defined(_WIN32)
typedef __int64 zuar_off;
#define zuar_fseek _fseeki64
#define zuar_ftell _ftelli64
#else
#include <sys/types.h>
typedef off_t zuar_off;
#define zuar_fseek fseeko
#define zuar_ftell ftello
#endif

/* Compressed bytes read from the input per step. */
#define IN_BUF 65536u
/* Decoded bytes discarded per step of a skip. */
#define SKIP_BUF 65536u

zuar_outer zuar_outer_detect(const unsigned char *b, size_t n)
{
    static const unsigned char gzip[2] = {0x1f, 0x8b};
    static const unsigned char zstd[4] = {0x28, 0xb5, 0x2f, 0xfd};
    static const unsigned char lz4[4] = {0x04, 0x22, 0x4d, 0x18};

    if (b == NULL) {
        return ZUAR_OUTER_NONE;
    }
    if (n >= sizeof gzip && memcmp(b, gzip, sizeof gzip) == 0) {
        return ZUAR_OUTER_GZIP;
    }
    if (n >= sizeof zstd && memcmp(b, zstd, sizeof zstd) == 0) {
        return ZUAR_OUTER_ZSTD;
    }
    if (n >= sizeof lz4 && memcmp(b, lz4, sizeof lz4) == 0) {
        return ZUAR_OUTER_LZ4;
    }
    return ZUAR_OUTER_NONE;
}

const char *zuar_outer_name(zuar_outer outer)
{
    switch (outer) {
    case ZUAR_OUTER_GZIP:
        return "gzip";
    case ZUAR_OUTER_ZSTD:
        return "zstd";
    case ZUAR_OUTER_LZ4:
        return "lz4";
    default:
        return NULL;
    }
}

struct zuar_dstream {
    const zukomp_api_v1 *api;
    zu_decoder *dec;
    zu_decoder_opts opts;
    zuar_read_fn read;
    void *ctx;
    uint64_t in_ofs, in_size;
    uint64_t in_used;      /* compressed bytes read into inbuf so far */
    size_t in_len, in_pos; /* inbuf holds in_len bytes, in_pos consumed */
    unsigned char *inbuf;  /* IN_BUF bytes */
    unsigned char *skip;   /* SKIP_BUF bytes, allocated by the first skip */
    uint64_t pos;          /* bytes yielded */
    zuar_dstream_bounds bounds;
    int ended;
    zuar_status failed;
};

/* zukomp's statuses, as the readers report them. A codec that is not
 * compiled in is UNSUPPORTED; everything the data can cause is MALFORMED,
 * but a checksum the data does not match, which is CRC as for a ZIP
 * member's CRC-32. */
static zuar_status from_zu(zu_status st)
{
    switch (st) {
    case ZU_ERR_CHECKSUM:
        return ZUAR_E_CRC;
    case ZU_ERR_MEMORY:
        return ZUAR_E_NOMEM;
    case ZU_ERR_UNSUPPORTED:
        return ZUAR_E_UNSUPPORTED;
    case ZU_ERR_INVALID_ARGUMENT:
    case ZU_ERR_INTERNAL:
        return ZUAR_E_ARG;
    default:
        return ZUAR_E_MALFORMED;
    }
}

zuar_status zuar_dstream_new(zuar_dstream **out, int codec,
                             zuar_read_fn read, void *ctx, uint64_t in_ofs,
                             uint64_t in_size,
                             const zuar_dstream_bounds *bounds)
{
    zuar_dstream *d;
    zu_codec zc;
    zu_status zs;

    if (out != NULL) {
        *out = NULL;
    }
    if (out == NULL || read == NULL || bounds == NULL ||
        bounds->max_ratio < 0 || in_ofs > UINT64_MAX - in_size) {
        return ZUAR_E_ARG;
    }
    switch (codec) {
    case ZUAR_OUTER_GZIP:
        zc = ZU_CODEC_GZIP;
        break;
    case ZUAR_OUTER_ZSTD:
    case ZUAR_CODEC_ZIP_ZSTD:
        zc = ZU_CODEC_ZSTD;
        break;
    case ZUAR_OUTER_LZ4:
        zc = ZU_CODEC_LZ4_FRAME;
        break;
    default:
        return ZUAR_E_ARG;
    }
    d = calloc(1, sizeof *d);
    if (d == NULL) {
        return ZUAR_E_NOMEM;
    }
    d->inbuf = malloc(IN_BUF);
    if (d->inbuf == NULL) {
        free(d);
        return ZUAR_E_NOMEM;
    }
    d->api = zuar_int_codec_api();
    d->read = read;
    d->ctx = ctx;
    d->in_ofs = in_ofs;
    d->in_size = in_size;
    d->bounds = *bounds;
    /* No max_output or max_ratio of zukomp's own: the bounds are checked
     * here, against what the stream as a whole has yielded, so the same
     * bytes give the same answer however the input is cut (zukomp checks
     * its ratio per call). Members and frames that follow one another are
     * one stream; bytes after the last are refused. */
    d->opts.struct_size = (uint32_t)sizeof d->opts;
    d->opts.codec = zc;
    d->opts.flags = ZU_DEC_CONCAT_MEMBERS | ZU_DEC_REJECT_TRAILING;
    zs = d->api->decoder_new(&d->dec, &d->opts);
    if (zs != ZU_OK) {
        free(d->inbuf);
        free(d);
        return from_zu(zs);
    }
    *out = d;
    return ZUAR_OK;
}

void zuar_dstream_free(zuar_dstream *d)
{
    if (d == NULL) {
        return;
    }
    if (d->dec != NULL) {
        d->api->decoder_free(d->dec);
    }
    free(d->inbuf);
    free(d->skip);
    free(d);
}

uint64_t zuar_dstream_tell(const zuar_dstream *d)
{
    return d == NULL ? 0 : d->pos;
}

zuar_status zuar_dstream_rewind(zuar_dstream *d)
{
    zu_status zs;

    if (d == NULL) {
        return ZUAR_E_ARG;
    }
    zs = d->api->decoder_reset(d->dec, &d->opts);
    if (zs != ZU_OK) {
        return d->failed = from_zu(zs);
    }
    d->in_used = 0;
    d->in_len = d->in_pos = 0;
    d->pos = 0;
    d->ended = 0;
    d->failed = ZUAR_OK;
    return ZUAR_OK;
}

/* The bounds, against everything yielded so far: refused as soon as the
 * stream passes one, so a bomb stops where it crosses. */
static zuar_status check_bounds(const zuar_dstream *d)
{
    if (d->bounds.cap > 0 && d->pos > d->bounds.cap) {
        return d->bounds.cap_status;
    }
    if (d->bounds.max_ratio > 0 &&
        (double)d->pos / (double)d->in_size > d->bounds.max_ratio) {
        return ZUAR_E_LIMIT_RATIO;
    }
    return ZUAR_OK;
}

zuar_status zuar_dstream_read(zuar_dstream *d, unsigned char *dst, size_t n,
                              size_t *got)
{
    if (got != NULL) {
        *got = 0;
    }
    if (d == NULL || got == NULL || (dst == NULL && n > 0)) {
        return ZUAR_E_ARG;
    }
    if (d->failed != ZUAR_OK) {
        return d->failed;
    }
    while (*got < n && !d->ended) {
        zu_buffer b;
        zu_flush flush;
        zu_status zs;
        zuar_status st;
        size_t used, produced;

        if (d->in_pos == d->in_len && d->in_used < d->in_size) {
            uint64_t left = d->in_size - d->in_used;
            size_t k = left < IN_BUF ? (size_t)left : IN_BUF;
            st = d->read(d->ctx, d->in_ofs + d->in_used, d->inbuf, k);
            if (st != ZUAR_OK) {
                return d->failed = st;
            }
            d->in_used += k;
            d->in_len = k;
            d->in_pos = 0;
        }
        /* Every call passes ZU_FINISH once the last input is in, as
         * zukomp requires; until then the codec takes what it can. */
        flush = d->in_used == d->in_size ? ZU_FINISH : ZU_RUN;
        b.src = d->inbuf;
        b.src_size = d->in_len;
        b.src_pos = d->in_pos;
        b.dst = dst + *got;
        b.dst_size = n - *got;
        b.dst_pos = 0;
        zs = d->api->decoder_process(d->dec, &b, flush);
        used = b.src_pos - d->in_pos;
        produced = b.dst_pos;
        d->in_pos = b.src_pos;
        *got += produced;
        d->pos += produced;
        if ((st = check_bounds(d)) != ZUAR_OK) {
            return d->failed = st;
        }
        if (zs == ZU_STREAM_END) {
            /* The last member or frame ended: nothing of the input may be
             * left (zukomp refuses what shares the buffer with the end;
             * this catches what a later buffer would have held). */
            if (d->in_pos < d->in_len || d->in_used < d->in_size) {
                return d->failed = ZUAR_E_MALFORMED;
            }
            d->ended = 1;
            break;
        }
        if (zs != ZU_OK && zs != ZU_NEED_INPUT && zs != ZU_NEED_OUTPUT) {
            /* The codec exists (zuar_dstream_new() made it), so a feature
             * it does not support is in the data: a gzip method other
             * than 8, which RFC 1952 is the only one to define, or a frame
             * flag the format reserves. */
            st = zs == ZU_ERR_UNSUPPORTED ? ZUAR_E_MALFORMED : from_zu(zs);
            return d->failed = st;
        }
        /* No progress with all the input in: the codec wants bytes that
         * are not there. zukomp reports truncation itself; this guards
         * the loop whatever a codec answers. */
        if (used == 0 && produced == 0 && flush == ZU_FINISH &&
            d->in_pos == d->in_len && *got < n) {
            return d->failed = ZUAR_E_MALFORMED;
        }
    }
    return ZUAR_OK;
}

zuar_status zuar_dstream_skip(zuar_dstream *d, uint64_t n)
{
    if (d == NULL) {
        return ZUAR_E_ARG;
    }
    if (n > 0 && d->skip == NULL && (d->skip = malloc(SKIP_BUF)) == NULL) {
        return ZUAR_E_NOMEM;
    }
    while (n > 0) {
        size_t want = n < SKIP_BUF ? (size_t)n : SKIP_BUF, got;
        zuar_status st = zuar_dstream_read(d, d->skip, want, &got);
        if (st != ZUAR_OK) {
            return st;
        }
        if (got < want) {
            return ZUAR_E_MALFORMED;
        }
        n -= got;
    }
    return ZUAR_OK;
}

/* ---- head, for detection ------------------------------------------------ */

typedef struct {
    const unsigned char *mem;
    FILE *file;
    uint64_t at; /* the file's position */
} head_input;

/* The detection reads the input once, in order, from the start, so a file
 * is read with fread() alone and needs no seek. */
static zuar_status head_read(void *ctx, uint64_t ofs, unsigned char *dst,
                             size_t n)
{
    head_input *in = ctx;
    if (in->mem != NULL) {
        memcpy(dst, in->mem + ofs, n);
        return ZUAR_OK;
    }
    if (ofs != in->at) {
        return ZUAR_E_READ;
    }
    if (fread(dst, 1, n, in->file) != n) {
        return ferror(in->file) ? ZUAR_E_READ : ZUAR_E_MALFORMED;
    }
    in->at += n;
    return ZUAR_OK;
}

zuar_status zuar_outer_head(zuar_outer outer, const unsigned char *mem,
                            size_t len, const char *path, unsigned char *buf,
                            size_t cap, size_t *got)
{
    static const zuar_dstream_bounds none = {0, ZUAR_OK, 0};
    head_input in;
    uint64_t size;
    zuar_dstream *d = NULL;
    zuar_status st;

    if (got != NULL) {
        *got = 0;
    }
    if (got == NULL || (buf == NULL && cap > 0) ||
        (path == NULL && mem == NULL && len > 0)) {
        return ZUAR_E_ARG;
    }
    memset(&in, 0, sizeof in);
    if (path != NULL) {
        zuar_off end;
        errno = 0;
        in.file = zuar_fopen(path, "rb");
        if (in.file == NULL) {
            return errno == ENOMEM ? ZUAR_E_NOMEM : ZUAR_E_OPEN;
        }
        /* The size says where the input ends, which the decoder needs to
         * know to finish; then the file is read in order from the start. */
        if (zuar_fseek(in.file, 0, SEEK_END) != 0 ||
            (end = zuar_ftell(in.file)) < 0 ||
            zuar_fseek(in.file, 0, SEEK_SET) != 0) {
            fclose(in.file);
            return ZUAR_E_READ;
        }
        size = (uint64_t)end;
    } else {
        in.mem = mem;
        size = len;
    }
    st = zuar_dstream_new(&d, (int)outer, head_read, &in, 0, size, &none);
    if (st == ZUAR_OK) {
        st = zuar_dstream_read(d, buf, cap, got);
        if (st != ZUAR_OK) {
            /* What decoded before the failure is the answer; the bytes the
             * failing call wrote are not counted. */
            *got = 0;
        }
        zuar_dstream_free(d);
    }
    if (in.file != NULL) {
        fclose(in.file);
    }
    if (st == ZUAR_E_NOMEM || st == ZUAR_E_READ || st == ZUAR_E_ARG) {
        return st;
    }
    return ZUAR_OK;
}
