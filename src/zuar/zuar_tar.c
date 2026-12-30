/* See zuar_tar.h. No R headers: this file builds into ctest/ and the fuzz
 * harness as it is.
 *
 * The header layouts are POSIX.1-2017's pax "ustar Interchange Format"
 * and "pax Interchange Format", and the GNU tar manual's "Basic Tar
 * Format" (struct posix_header, struct oldgnu_header, struct
 * sparse_header); the reading rules follow Go's archive/tar (go1.25.0:
 * reader.go, format.go, strconv.go), named below where they apply. */
#if !defined(_WIN32)
/* fseeko() and ftello(), with a 64-bit off_t on 32-bit Linux. */
#define _FILE_OFFSET_BITS 64
#define _POSIX_C_SOURCE 200809L
#endif

#include "zuar_tar.h"
#include "zuar_fs.h"
#include "zuar_codec.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

#define BLOCK ZUAR_TAR_BLOCK
/* Bytes read from the file per step of a member's data. */
#define IO_BUF 65536u
#define INT63_MAX UINT64_C(0x7FFFFFFFFFFFFFFF)

/* The header's fields: offset and length (POSIX ustar; GNU and star where
 * they differ). */
#define F_NAME 0, 100
#define F_MODE 100, 8
#define F_UID 108, 8
#define F_GID 116, 8
#define F_SIZE 124, 12
#define F_MTIME 136, 12
#define F_CHKSUM 148, 8
#define O_TYPEFLAG 156
#define F_LINKNAME 157, 100
#define O_MAGIC 257
#define O_VERSION 263
#define F_DEVMAJOR 329, 8
#define F_DEVMINOR 337, 8
#define F_PREFIX 345, 155
#define F_STAR_PREFIX 345, 131
#define O_STAR_TRAILER 508
#define F_GNU_ATIME 345, 12
#define F_GNU_CTIME 357, 12
#define O_GNU_SPARSE 386     /* 4 entries of offset[12], numbytes[12] */
#define O_GNU_EXTENDED 482
#define F_GNU_REALSIZE 483, 12
#define O_EXT_EXTENDED 504   /* in a sparse extension block: 21 entries */

typedef enum { FMT_V7, FMT_USTAR, FMT_STAR, FMT_GNU } header_format;

struct zuar_tar {
    const unsigned char *mem; /* the bytes of a memory archive */
    FILE *file;               /* the open file of a path */
    uint64_t in_size;         /* bytes in the input */
    zuar_outer outer;         /* its outer compression, or none */
    zuar_dstream *ds;         /* the decoder of an outer compression */
    uint64_t size;            /* bytes of tar: in_size, or what the outer
                                 compression decodes to */
    zuar_limits limits;
    zuar_tar_entry *entries;
    size_t n, cap;
    double total; /* sizes of the members so far */
    unsigned char *buf; /* IO_BUF bytes, for streams */
    unsigned char *chunk;
    size_t chunk_cap;
};

/* ---- input ------------------------------------------------------------- */

/* Reads n bytes at ofs of the input, all of them or none: bytes the input
 * does not hold are ZUAR_E_MALFORMED (a member past the end, or a file
 * that shrank since it was opened); a failed seek or read is ZUAR_E_READ.
 * A zuar_read_fn, for the outer compression's decoder. */
static zuar_status input_at(void *ctx, uint64_t ofs, unsigned char *dst,
                            size_t n)
{
    zuar_tar *t = ctx;
    size_t got;

    if (ofs > t->in_size || (uint64_t)n > t->in_size - ofs) {
        return ZUAR_E_MALFORMED;
    }
    if (n == 0) {
        return ZUAR_OK;
    }
    if (t->mem != NULL) {
        memcpy(dst, t->mem + ofs, n);
        return ZUAR_OK;
    }
    {
        int err = 0;
        got = zuar_read_at(t->file, ofs, dst, n, &err);
        if (got != n) {
            return err ? ZUAR_E_READ : ZUAR_E_MALFORMED;
        }
    }
    return ZUAR_OK;
}

/* Reads n bytes at ofs of the tar, as input_at() does. Under an outer
 * compression the tar is the decoded stream, which moves forward only: a
 * read behind where it stands starts it again from the first compressed
 * byte, and one ahead decodes and discards the bytes between. The walk at
 * open and a member's stream both read forward, so each pays one pass. */
static zuar_status read_at(zuar_tar *t, uint64_t ofs, unsigned char *dst,
                           size_t n)
{
    zuar_status st;
    uint64_t at;
    size_t got;

    if (t->ds == NULL) {
        return input_at(t, ofs, dst, n);
    }
    if (ofs > t->size || (uint64_t)n > t->size - ofs) {
        return ZUAR_E_MALFORMED;
    }
    at = zuar_dstream_tell(t->ds);
    if (ofs < at) {
        if ((st = zuar_dstream_rewind(t->ds)) != ZUAR_OK) {
            return st;
        }
        at = 0;
    }
    if (ofs > at && (st = zuar_dstream_skip(t->ds, ofs - at)) != ZUAR_OK) {
        return st;
    }
    if ((st = zuar_dstream_read(t->ds, dst, n, &got)) != ZUAR_OK) {
        return st;
    }
    /* The stream decoded to t->size bytes at open; fewer now is an input
     * that changed since. */
    return got == n ? ZUAR_OK : ZUAR_E_MALFORMED;
}

/* The outer compression's first pass, at open: the whole stream decoded
 * and discarded, so that a corrupt or truncated stream, a checksum that
 * does not match and bytes after the end are refused before anything is
 * listed or read, and so that the tar's size is known. max_total bounds
 * the bytes decoded and max_ratio those bytes over the compressed input's,
 * both checked as the bytes come (design section 6). The stream is then
 * rewound for the walk. */
static zuar_status outer_open(zuar_tar *t)
{
    zuar_dstream_bounds bounds;
    zuar_status st;
    uint64_t cap = UINT64_C(9007199254740992); /* 2^53 */

    if (t->limits.max_total < (double)cap) {
        cap = (uint64_t)t->limits.max_total;
    }
    bounds.cap = cap;
    bounds.cap_status = ZUAR_E_LIMIT_TOTAL;
    bounds.max_ratio = t->limits.max_ratio;
    st = zuar_dstream_new(&t->ds, (int)t->outer, input_at, t, 0, t->in_size,
                          &bounds);
    if (st != ZUAR_OK) {
        return st;
    }
    for (;;) {
        size_t got;
        if (t->buf == NULL && (t->buf = malloc(IO_BUF)) == NULL) {
            return ZUAR_E_NOMEM;
        }
        st = zuar_dstream_read(t->ds, t->buf, IO_BUF, &got);
        if (st != ZUAR_OK) {
            return st;
        }
        if (got < IO_BUF) {
            break;
        }
    }
    t->size = zuar_dstream_tell(t->ds);
    return zuar_dstream_rewind(t->ds);
}

/* ---- fields ------------------------------------------------------------ */

/* Go's parseString: the bytes before the first NUL. */
static size_t cstr_len(const unsigned char *p, size_t n)
{
    const unsigned char *z = memchr(p, 0, n);
    return z != NULL ? (size_t)(z - p) : n;
}

int zuar_tar_numeric(const unsigned char *b, size_t n, int64_t *out)
{
    uint64_t x = 0;

    if (out == NULL || (b == NULL && n > 0)) {
        return -1;
    }
    *out = 0;
    if (n > 0 && (b[0] & 0x80u) != 0) {
        /* Base-256 (GNU): -a-1 == ~a, so a negative number's bytes are
         * inverted, read, and the result inverted back. */
        unsigned char inv = (b[0] & 0x40u) != 0 ? 0xffu : 0x00u;
        for (size_t i = 0; i < n; i++) {
            unsigned char c = (unsigned char)(b[i] ^ inv);
            if (i == 0) {
                c &= 0x7fu;
            }
            if ((x >> 56) > 0) {
                return -1;
            }
            x = (x << 8) | c;
        }
        if ((x >> 63) > 0) {
            return -1;
        }
        *out = inv == 0xffu ? -(int64_t)x - 1 : (int64_t)x;
        return 0;
    }
    {
        /* Octal: trim spaces and NULs at both ends, cut at a NUL left
         * inside, and require octal digits only (strconv.ParseUint base 8,
         * 64 bits). */
        size_t lo = 0, hi = n;
        while (lo < hi && (b[lo] == ' ' || b[lo] == 0)) {
            lo++;
        }
        while (hi > lo && (b[hi - 1] == ' ' || b[hi - 1] == 0)) {
            hi--;
        }
        if (lo == hi) {
            return 0;
        }
        hi = lo + cstr_len(b + lo, hi - lo);
        if (lo == hi) {
            return -1; /* ParseUint("") */
        }
        for (size_t i = lo; i < hi; i++) {
            if (b[i] < '0' || b[i] > '7') {
                return -1;
            }
            if ((x >> 61) > 0) {
                return -1; /* past 64 bits */
            }
            x = (x << 3) | (uint64_t)(b[i] - '0');
        }
        /* Go converts to int64, wrapping; a size that wraps negative is
         * refused later, as there. */
        *out = (int64_t)x;
        return 0;
    }
}

/* strconv.ParseInt(s, 10, 64): an optional sign, then decimal digits. */
static int parse_int(const char *s, size_t n, int64_t *out)
{
    size_t i = 0;
    int neg = 0;
    uint64_t x = 0, lim;

    if (n > 0 && (s[0] == '+' || s[0] == '-')) {
        neg = s[0] == '-';
        i = 1;
    }
    if (i == n) {
        return -1;
    }
    lim = neg ? INT63_MAX + 1u : INT63_MAX;
    for (; i < n; i++) {
        if (s[i] < '0' || s[i] > '9') {
            return -1;
        }
        if (x > (lim - (uint64_t)(s[i] - '0')) / 10u) {
            return -1;
        }
        x = x * 10u + (uint64_t)(s[i] - '0');
    }
    if (neg) {
        *out = x == INT63_MAX + 1u ? INT64_MIN : -(int64_t)x;
    } else {
        *out = (int64_t)x;
    }
    return 0;
}

int zuar_tar_pax_time(const char *s, size_t n, double *out)
{
    const char *dot;
    size_t ns;
    int64_t secs;
    double frac = 0, scale = 0.1;

    if (out == NULL || (s == NULL && n > 0)) {
        return -1;
    }
    dot = n > 0 ? memchr(s, '.', n) : NULL;
    ns = dot != NULL ? (size_t)(dot - s) : n;
    if (parse_int(s, ns, &secs) != 0) {
        return -1;
    }
    if (dot != NULL) {
        size_t k = 0;
        for (size_t i = ns + 1; i < n; i++, k++) {
            if (s[i] < '0' || s[i] > '9') {
                return -1;
            }
            if (k < 9) {
                frac += (s[i] - '0') * scale;
                scale /= 10;
            }
        }
    }
    *out = ns > 0 && s[0] == '-' ? (double)secs - frac : (double)secs + frac;
    return 0;
}

int zuar_tar_checksum_ok(const unsigned char *b)
{
    int64_t want;
    uint64_t u = 0;
    int64_t sg = 0;

    if (b == NULL || zuar_tar_numeric(b + 148, 8, &want) != 0) {
        return 0;
    }
    for (size_t i = 0; i < BLOCK; i++) {
        unsigned char c = i >= 148 && i < 156 ? ' ' : b[i];
        u += c;
        sg += (signed char)c;
    }
    return want == (int64_t)u || want == sg;
}

const char *zuar_tar_compressed(const unsigned char *b, size_t n)
{
    static const struct {
        const char *name;
        unsigned char magic[6];
        size_t len;
    } kinds[] = {
        {"gzip", {0x1f, 0x8b}, 2},
        {"compress", {0x1f, 0x9d}, 2},
        {"bzip2", {'B', 'Z', 'h'}, 3},
        {"xz", {0xfd, '7', 'z', 'X', 'Z', 0x00}, 6},
        {"zstd", {0x28, 0xb5, 0x2f, 0xfd}, 4},
        {"lz4", {0x04, 0x22, 0x4d, 0x18}, 4},
    };
    if (b == NULL) {
        return NULL;
    }
    for (size_t k = 0; k < sizeof kinds / sizeof kinds[0]; k++) {
        if (n >= kinds[k].len && memcmp(b, kinds[k].magic, kinds[k].len) == 0) {
            return kinds[k].name;
        }
    }
    return NULL;
}

static int all_zero(const unsigned char *b, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        if (b[i] != 0) {
            return 0;
        }
    }
    return 1;
}

/* Go's block.getFormat(), the checksum having passed. */
static header_format format_of(const unsigned char *b)
{
    static const unsigned char ustar[6] = {'u', 's', 't', 'a', 'r', 0};
    static const unsigned char gnu[8] = {'u', 's', 't', 'a', 'r', ' ', ' ', 0};
    static const unsigned char star[4] = {'t', 'a', 'r', 0};
    if (memcmp(b + O_MAGIC, ustar, 6) == 0) {
        return memcmp(b + O_STAR_TRAILER, star, 4) == 0 ? FMT_STAR : FMT_USTAR;
    }
    if (memcmp(b + O_MAGIC, gnu, 8) == 0) {
        return FMT_GNU;
    }
    return FMT_V7;
}

/* ---- UTF-8 ------------------------------------------------------------- */

/* RFC 3629: no overlong forms, no surrogates, nothing past U+10FFFF. */
static int utf8_valid(const unsigned char *s, size_t n)
{
    size_t i = 0;
    while (i < n) {
        unsigned char c = s[i];
        size_t k;
        uint32_t cp;
        if (c < 0x80) {
            i++;
            continue;
        }
        if (c >= 0xc2 && c <= 0xdf) {
            k = 1;
            cp = c & 0x1fu;
        } else if (c >= 0xe0 && c <= 0xef) {
            k = 2;
            cp = c & 0x0fu;
        } else if (c >= 0xf0 && c <= 0xf4) {
            k = 3;
            cp = c & 0x07u;
        } else {
            return 0;
        }
        if (n - i <= k) {
            return 0;
        }
        for (size_t j = 1; j <= k; j++) {
            if ((s[i + j] & 0xc0u) != 0x80u) {
                return 0;
            }
            cp = (cp << 6) | (s[i + j] & 0x3fu);
        }
        if ((k == 2 && (cp < 0x800 || (cp >= 0xd800 && cp <= 0xdfff))) ||
            (k == 3 && (cp < 0x10000 || cp > 0x10ffff))) {
            return 0;
        }
        i += k + 1;
    }
    return 1;
}

/* s[0..n) as a new NUL-terminated UTF-8 string: as it is when well-formed
 * UTF-8, otherwise each byte read as ISO 8859-1 (so no byte is lost and
 * the same bytes always give the same name). NULL when out of memory. */
static char *to_utf8(const unsigned char *s, size_t n, size_t *out_len)
{
    char *out;
    size_t k = 0;
    int ok = utf8_valid(s, n);

    if (n > (SIZE_MAX - 1) / 2) {
        return NULL;
    }
    out = malloc(ok ? n + 1 : 2 * n + 1);
    if (out == NULL) {
        return NULL;
    }
    for (size_t i = 0; i < n; i++) {
        if (ok || s[i] < 0x80) {
            out[k++] = (char)s[i];
        } else {
            out[k++] = (char)(0xc0u | (s[i] >> 6));
            out[k++] = (char)(0x80u | (s[i] & 0x3fu));
        }
    }
    out[k] = '\0';
    *out_len = k;
    return out;
}

/* ---- the walk ---------------------------------------------------------- */

/* A growable byte string. */
typedef struct {
    unsigned char *p;
    size_t n;
    int set;
} bytes;

static void bytes_free(bytes *b)
{
    free(b->p);
    b->p = NULL;
    b->n = 0;
    b->set = 0;
}

static zuar_status bytes_set(bytes *b, const unsigned char *p, size_t n)
{
    unsigned char *q = malloc(n > 0 ? n : 1);
    if (q == NULL) {
        return ZUAR_E_NOMEM;
    }
    if (n > 0) {
        memcpy(q, p, n);
    }
    free(b->p);
    b->p = q;
    b->n = n;
    b->set = 1;
    return ZUAR_OK;
}

/* What the pax and GNU records before an entry say about it. */
typedef struct {
    int have_pax;       /* an 'x' header came */
    bytes path, linkpath;
    int has_size;
    int64_t size;
    int has_mtime;
    double mtime;
    /* GNU sparse records (pax formats 0.0, 0.1 and 1.0). */
    bytes sp_major, sp_minor, sp_name, sp_size, sp_realsize;
    int sp_map; /* GNU.sparse.map, or GNU.sparse.offset/numbytes pairs */
    bytes long_name, long_link; /* GNU 'L' and 'K' */
} pending;

static void pending_clear(pending *m)
{
    bytes_free(&m->path);
    bytes_free(&m->linkpath);
    bytes_free(&m->sp_major);
    bytes_free(&m->sp_minor);
    bytes_free(&m->sp_name);
    bytes_free(&m->sp_size);
    bytes_free(&m->sp_realsize);
    bytes_free(&m->long_name);
    bytes_free(&m->long_link);
    m->have_pax = 0;
    m->has_size = 0;
    m->has_mtime = 0;
    m->sp_map = 0;
}

static void pax_clear(pending *m)
{
    bytes_free(&m->path);
    bytes_free(&m->linkpath);
    bytes_free(&m->sp_major);
    bytes_free(&m->sp_minor);
    bytes_free(&m->sp_name);
    bytes_free(&m->sp_size);
    bytes_free(&m->sp_realsize);
    m->have_pax = 0;
    m->has_size = 0;
    m->has_mtime = 0;
    m->sp_map = 0;
}

static int key_is(const char *k, size_t kn, const char *want)
{
    return strlen(want) == kn && memcmp(k, want, kn) == 0;
}

static int has_nul(const char *s, size_t n)
{
    return n > 0 && memchr(s, 0, n) != NULL;
}

/* Go's parsePAX and parsePAXRecord over buf[0..n), with mergePAX's checks
 * of the values zuarchive or Go reads. Records go into *m when apply is 1
 * (an 'x' header); a global 'g' header is only checked. */
static zuar_status parse_pax(const unsigned char *buf, size_t n, pending *m,
                             int apply)
{
    const char *s = (const char *)buf;
    size_t pos = 0;
    int sparse_pairs = 0; /* GNU.sparse.offset/numbytes seen, in order */
    zuar_status st;

    while (pos < n) {
        const char *rec = s + pos, *sp, *eq, *k, *v;
        size_t left = n - pos, len_digits, kn, vn;
        int64_t len;

        sp = memchr(rec, ' ', left);
        if (sp == NULL) {
            return ZUAR_E_MALFORMED;
        }
        len_digits = (size_t)(sp - rec);
        if (parse_int(rec, len_digits, &len) != 0 || len < 5 ||
            (uint64_t)len > (uint64_t)left ||
            (uint64_t)len <= (uint64_t)len_digits + 1u) {
            return ZUAR_E_MALFORMED;
        }
        /* rec[len - 1] ends the record with a newline. */
        if (rec[len - 1] != '\n') {
            return ZUAR_E_MALFORMED;
        }
        k = sp + 1;
        eq = memchr(k, '=', (size_t)(rec + len - 1 - k));
        if (eq == NULL) {
            return ZUAR_E_MALFORMED;
        }
        kn = (size_t)(eq - k);
        v = eq + 1;
        vn = (size_t)(rec + len - 1 - v);
        /* validPAXRecord: a key, with no NUL; no NUL in a path or name,
         * GNU.sparse.name included, which replaces the member's name. */
        if (kn == 0) {
            return ZUAR_E_MALFORMED;
        }
        if (key_is(k, kn, "path") || key_is(k, kn, "linkpath") ||
            key_is(k, kn, "GNU.sparse.name")) {
            if (has_nul(v, vn)) {
                return ZUAR_E_NAME;
            }
        } else if (key_is(k, kn, "uname") || key_is(k, kn, "gname")) {
            if (has_nul(v, vn)) {
                return ZUAR_E_MALFORMED;
            }
        } else if (has_nul(k, kn)) {
            return ZUAR_E_MALFORMED;
        }
        pos += (size_t)len;

        /* parsePAX: the sparse 0.0 pairs, in order, with no comma. */
        if (key_is(k, kn, "GNU.sparse.offset") ||
            key_is(k, kn, "GNU.sparse.numbytes")) {
            int want_offset = sparse_pairs % 2 == 0;
            if (want_offset != key_is(k, kn, "GNU.sparse.offset") ||
                memchr(v, ',', vn) != NULL) {
                return ZUAR_E_MALFORMED;
            }
            sparse_pairs++;
            if (apply) {
                m->sp_map = 1;
            }
            continue;
        }
        if (!apply) {
            continue;
        }
        /* mergePAX: an empty value keeps the header's own. */
        st = ZUAR_OK;
        if (key_is(k, kn, "path")) {
            st = vn > 0 ? bytes_set(&m->path, (const unsigned char *)v, vn)
                        : (bytes_free(&m->path), ZUAR_OK);
        } else if (key_is(k, kn, "linkpath")) {
            st = vn > 0 ? bytes_set(&m->linkpath, (const unsigned char *)v, vn)
                        : (bytes_free(&m->linkpath), ZUAR_OK);
        } else if (vn == 0) {
            /* Kept as it is; the sparse keys below are then not set. */
            if (key_is(k, kn, "size")) {
                m->has_size = 0;
            } else if (key_is(k, kn, "mtime")) {
                m->has_mtime = 0;
            } else if (key_is(k, kn, "GNU.sparse.map")) {
                m->sp_map = 0;
            }
        } else if (key_is(k, kn, "size")) {
            if (parse_int(v, vn, &m->size) != 0) {
                return ZUAR_E_MALFORMED;
            }
            m->has_size = 1;
        } else if (key_is(k, kn, "mtime")) {
            if (zuar_tar_pax_time(v, vn, &m->mtime) != 0) {
                return ZUAR_E_MALFORMED;
            }
            m->has_mtime = 1;
        } else if (key_is(k, kn, "atime") || key_is(k, kn, "ctime")) {
            double ignored;
            if (zuar_tar_pax_time(v, vn, &ignored) != 0) {
                return ZUAR_E_MALFORMED;
            }
        } else if (key_is(k, kn, "uid") || key_is(k, kn, "gid")) {
            int64_t ignored;
            if (parse_int(v, vn, &ignored) != 0) {
                return ZUAR_E_MALFORMED;
            }
        } else if (key_is(k, kn, "GNU.sparse.major")) {
            st = bytes_set(&m->sp_major, (const unsigned char *)v, vn);
        } else if (key_is(k, kn, "GNU.sparse.minor")) {
            st = bytes_set(&m->sp_minor, (const unsigned char *)v, vn);
        } else if (key_is(k, kn, "GNU.sparse.name")) {
            st = bytes_set(&m->sp_name, (const unsigned char *)v, vn);
        } else if (key_is(k, kn, "GNU.sparse.size")) {
            st = bytes_set(&m->sp_size, (const unsigned char *)v, vn);
        } else if (key_is(k, kn, "GNU.sparse.realsize")) {
            st = bytes_set(&m->sp_realsize, (const unsigned char *)v, vn);
        } else if (key_is(k, kn, "GNU.sparse.map")) {
            m->sp_map = 1;
        }
        if (st != ZUAR_OK) {
            return st;
        }
    }
    if (sparse_pairs % 2 != 0) {
        /* Go joins an odd list into GNU.sparse.map, which its sparse map
         * reader then refuses. */
        return ZUAR_E_MALFORMED;
    }
    return ZUAR_OK;
}

static int bytes_is(const bytes *b, const char *s)
{
    return b->set && b->n == strlen(s) && memcmp(b->p, s, b->n) == 0;
}

/* readGNUSparsePAXHeaders: 1 for a pax sparse file, with *real its size
 * (unchanged when no size record), 0 for none, -1 for a bad size. */
static int pax_sparse(const pending *m, int64_t *real)
{
    const bytes *sz;
    int is;

    if (bytes_is(&m->sp_major, "0") &&
        (bytes_is(&m->sp_minor, "0") || bytes_is(&m->sp_minor, "1"))) {
        is = 1;
    } else if (bytes_is(&m->sp_major, "1") && bytes_is(&m->sp_minor, "0")) {
        is = 1;
    } else if ((m->sp_major.set && m->sp_major.n > 0) ||
               (m->sp_minor.set && m->sp_minor.n > 0)) {
        return 0; /* an unknown version: read as a regular file, as Go */
    } else {
        is = m->sp_map;
    }
    if (!is) {
        return 0;
    }
    sz = m->sp_size.set && m->sp_size.n > 0 ? &m->sp_size : &m->sp_realsize;
    if (sz->set && sz->n > 0 &&
        parse_int((const char *)sz->p, sz->n, real) != 0) {
        return -1;
    }
    return 1;
}

/* validateSparseEntries for one entry after prev_end: in order, no
 * overlap, inside size. */
static int sparse_entry_ok(int64_t off, int64_t len, int64_t size,
                           int64_t *prev_end)
{
    if (off < 0 || len < 0 || off > INT64_MAX - len || off + len > size ||
        *prev_end > off) {
        return 0;
    }
    *prev_end = off + len;
    return 1;
}

/* The old GNU sparse map ('S'): the four entries in the header, then
 * extension blocks while the "isextended" byte is set. Advances *pos past
 * the extension blocks; sets *real to the realsize field. */
static zuar_status old_gnu_sparse(zuar_tar *t, const unsigned char *hdr,
                                  uint64_t *pos, int64_t *real)
{
    unsigned char blk[BLOCK];
    const unsigned char *s = hdr + O_GNU_SPARSE;
    size_t entries = 4;
    int extended = hdr[O_GNU_EXTENDED] != 0;
    int64_t prev_end = 0;
    zuar_status st;

    if (zuar_tar_numeric(hdr + 483, 12, real) != 0) {
        return ZUAR_E_MALFORMED;
    }
    for (;;) {
        for (size_t i = 0; i < entries; i++) {
            int64_t off, len;
            if (s[i * 24] == 0) {
                break;
            }
            if (zuar_tar_numeric(s + i * 24, 12, &off) != 0 ||
                zuar_tar_numeric(s + i * 24 + 12, 12, &len) != 0 ||
                !sparse_entry_ok(off, len, *real, &prev_end)) {
                return ZUAR_E_MALFORMED;
            }
        }
        if (!extended) {
            break;
        }
        if ((st = read_at(t, *pos, blk, BLOCK)) != ZUAR_OK) {
            return st;
        }
        *pos += BLOCK;
        s = blk;
        entries = 21;
        extended = blk[O_EXT_EXTENDED] != 0;
    }
    return *real < 0 ? ZUAR_E_MALFORMED : ZUAR_OK;
}

static zuar_status add_entry(zuar_tar *t, zuar_tar_entry *e)
{
    if (t->n == t->cap) {
        size_t cap = t->cap == 0 ? 16 : t->cap * 2;
        zuar_tar_entry *p;
        if (cap > SIZE_MAX / sizeof *p) {
            return ZUAR_E_NOMEM;
        }
        p = realloc(t->entries, cap * sizeof *p);
        if (p == NULL) {
            return ZUAR_E_NOMEM;
        }
        t->entries = p;
        t->cap = cap;
    }
    t->entries[t->n++] = *e;
    return ZUAR_OK;
}

static int header_only(char flag)
{
    return flag == '1' || flag == '2' || flag == '3' || flag == '4' ||
           flag == '5' || flag == '6';
}

/* Reads a record's data, data_size bytes at pos, into *out. */
static zuar_status read_special(zuar_tar *t, uint64_t pos, int64_t data_size,
                                bytes *out)
{
    zuar_status st;
    if ((uint64_t)data_size > ZUAR_TAR_SPECIAL_MAX) {
        return ZUAR_E_MALFORMED;
    }
    if (pos > t->size || (uint64_t)data_size > t->size - pos) {
        return ZUAR_E_MALFORMED;
    }
    free(out->p);
    out->p = malloc(data_size > 0 ? (size_t)data_size : 1);
    out->n = 0;
    out->set = 0;
    if (out->p == NULL) {
        return ZUAR_E_NOMEM;
    }
    if ((st = read_at(t, pos, out->p, (size_t)data_size)) != ZUAR_OK) {
        return st;
    }
    out->n = (size_t)data_size;
    out->set = 1;
    return ZUAR_OK;
}

/* One member's header block hdr at *pos (the block already read and its
 * checksum passed): its fields, merged with what *m holds, as a new entry.
 * Advances *pos past the header, any sparse extension blocks and the data
 * with its padding. A pax or GNU record updates *m instead. */
static zuar_status take_header(zuar_tar *t, const unsigned char *hdr,
                               uint64_t *pos, pending *m)
{
    header_format fmt = format_of(hdr);
    char flag = (char)hdr[O_TYPEFLAG];
    int64_t size, mtime, scratch;
    int bad = 0;
    uint64_t data_size, after;
    unsigned char name[256 + 1];
    size_t name_n, link_n;
    const unsigned char *name_p, *link_p;
    zuar_tar_entry e;
    zuar_status st;
    int sparse = 0;
    int64_t real = 0;

    /* readHeader: every numeric field parses, or the header is bad. */
    bad |= zuar_tar_numeric(hdr + 100, 8, &scratch);  /* mode */
    bad |= zuar_tar_numeric(hdr + 108, 8, &scratch);  /* uid */
    bad |= zuar_tar_numeric(hdr + 116, 8, &scratch);  /* gid */
    bad |= zuar_tar_numeric(hdr + 124, 12, &size);
    bad |= zuar_tar_numeric(hdr + 136, 12, &mtime);
    name_n = cstr_len(hdr, 100);
    memcpy(name, hdr, name_n);
    if (fmt != FMT_V7) {
        size_t pre_n = 0;
        const unsigned char *pre = NULL;
        bad |= zuar_tar_numeric(hdr + 329, 8, &scratch); /* devmajor */
        bad |= zuar_tar_numeric(hdr + 337, 8, &scratch); /* devminor */
        if (fmt == FMT_USTAR) {
            pre = hdr + 345;
            pre_n = cstr_len(pre, 155);
        } else if (fmt == FMT_STAR) {
            pre = hdr + 345;
            pre_n = cstr_len(pre, 131);
        } else {
            /* GNU's atime and ctime, where a pre-Go1.8 writer put a ustar
             * prefix: when they do not parse and the bytes are ASCII, they
             * are that prefix, as Go reads them. */
            int64_t a = 0, c = 0;
            int bad_times = 0;
            if (hdr[345] != 0) {
                bad_times |= zuar_tar_numeric(hdr + 345, 12, &a);
            }
            if (hdr[357] != 0) {
                bad_times |= zuar_tar_numeric(hdr + 357, 12, &c);
            }
            if (bad_times) {
                size_t k = cstr_len(hdr + 345, 155), i;
                for (i = 0; i < k && hdr[345 + i] < 0x80; i++) {
                }
                if (i == k) {
                    pre = hdr + 345;
                    pre_n = k;
                }
            }
        }
        if (pre_n > 0) {
            memcpy(name, pre, pre_n);
            name[pre_n] = '/';
            memcpy(name + pre_n + 1, hdr, name_n);
            name_n += pre_n + 1;
        }
    }
    if (bad) {
        return ZUAR_E_MALFORMED;
    }

    /* handleRegularFile: header-only types carry no data. */
    if (!header_only(flag) && size < 0) {
        return ZUAR_E_MALFORMED;
    }
    *pos += BLOCK;

    if (flag == 'x' || flag == 'g' || flag == 'L' || flag == 'K') {
        bytes data = {NULL, 0, 0};
        uint64_t padded;
        st = read_special(t, *pos, size, &data);
        if (st == ZUAR_OK) {
            if (flag == 'x') {
                pax_clear(m);
                m->have_pax = 1;
                st = parse_pax(data.p, data.n, m, 1);
            } else if (flag == 'g') {
                st = parse_pax(data.p, data.n, m, 0);
            } else {
                size_t k = cstr_len(data.p, data.n);
                st = bytes_set(flag == 'L' ? &m->long_name : &m->long_link,
                               data.p, k);
            }
        }
        bytes_free(&data);
        if (st != ZUAR_OK) {
            return st;
        }
        padded = ((uint64_t)size + BLOCK - 1) / BLOCK * BLOCK;
        *pos = padded > t->size - *pos ? t->size : *pos + padded;
        return ZUAR_OK;
    }

    /* A member: merge the records (mergePAX, then the GNU long names). */
    if (m->has_size) {
        size = m->size;
    }
    name_p = name;
    if (m->path.set) {
        name_p = m->path.p;
        name_n = m->path.n;
    }
    link_p = hdr + 157;
    link_n = cstr_len(hdr + 157, 100);
    if (m->linkpath.set) {
        link_p = m->linkpath.p;
        link_n = m->linkpath.n;
    }
    if (m->long_name.set && m->long_name.n > 0) {
        name_p = m->long_name.p;
        name_n = m->long_name.n;
    }
    if (m->long_link.set && m->long_link.n > 0) {
        link_p = m->long_link.p;
        link_n = m->long_link.n;
    }
    if (flag == '\0') {
        flag = name_n > 0 && name_p[name_n - 1] == '/' ? '5' : '0';
    }
    data_size = 0;
    if (!header_only(flag)) {
        if (size < 0) {
            return ZUAR_E_MALFORMED;
        }
        data_size = (uint64_t)size;
    }
    /* handleSparseFile. */
    real = size;
    if (flag == 'S') {
        if (fmt != FMT_GNU) {
            return ZUAR_E_MALFORMED;
        }
        if ((st = old_gnu_sparse(t, hdr, pos, &real)) != ZUAR_OK) {
            return st;
        }
        sparse = 1;
    } else if (m->have_pax) {
        int r = pax_sparse(m, &real);
        if (r < 0) {
            return ZUAR_E_MALFORMED;
        }
        if (r > 0) {
            if (header_only(flag) || real < 0) {
                return ZUAR_E_MALFORMED;
            }
            sparse = 1;
            if (m->sp_name.set && m->sp_name.n > 0) {
                name_p = m->sp_name.p;
                name_n = m->sp_name.n;
            }
        }
    }
    /* The member's data, wholly inside the input. */
    if (*pos > t->size || data_size > t->size - *pos) {
        return ZUAR_E_MALFORMED;
    }

    memset(&e, 0, sizeof e);
    e.mtime = m->has_mtime ? m->mtime : (double)mtime;
    e.typeflag = flag;
    e.sparse = sparse;
    e.stored = data_size;
    e.data_ofs = *pos;
    e.size = header_only(flag) ? 0 : (uint64_t)real;
    switch (flag) {
    case '0':
    case '7':
    case 'S':
        e.type = ZUAR_TYPE_FILE;
        break;
    case '1':
        e.type = ZUAR_TYPE_HARDLINK;
        break;
    case '2':
        e.type = ZUAR_TYPE_SYMLINK;
        break;
    case '5':
        e.type = ZUAR_TYPE_DIR;
        break;
    default:
        e.type = ZUAR_TYPE_OTHER;
        break;
    }
    if (e.type == ZUAR_TYPE_OTHER) {
        e.sparse = 0;
    }
    after = data_size + (BLOCK - data_size % BLOCK) % BLOCK;
    *pos = after > t->size - *pos ? t->size : *pos + after;

    /* The limits, as each member is reached. */
    if ((double)t->n + 1 > t->limits.max_entries) {
        return ZUAR_E_LIMIT_ENTRIES;
    }
    e.name = to_utf8(name_p, name_n, &e.name_len);
    if (e.name == NULL) {
        return ZUAR_E_NOMEM;
    }
    if ((double)e.name_len > t->limits.max_name) {
        free(e.name);
        return ZUAR_E_LIMIT_NAME;
    }
    if (t->limits.max_total - t->total < (double)e.size) {
        free(e.name);
        return ZUAR_E_LIMIT_TOTAL;
    }
    e.link = to_utf8(link_p, link_n, &e.link_len);
    if (e.link == NULL) {
        free(e.name);
        return ZUAR_E_NOMEM;
    }
    if ((st = add_entry(t, &e)) != ZUAR_OK) {
        free(e.name);
        free(e.link);
        return st;
    }
    t->total += (double)e.size;
    pending_clear(m);
    return ZUAR_OK;
}

static int pending_any(const pending *m)
{
    return m->have_pax || m->long_name.set || m->long_link.set;
}

static zuar_status walk(zuar_tar *t)
{
    unsigned char blk[BLOCK];
    uint64_t pos = 0;
    pending m;
    zuar_status st = ZUAR_OK;

    memset(&m, 0, sizeof m);
    for (;;) {
        if (pos == t->size) {
            break; /* the end, at a block boundary, with no end marker */
        }
        if ((st = read_at(t, pos, blk, BLOCK)) != ZUAR_OK) {
            break; /* a partial block */
        }
        if (all_zero(blk, BLOCK)) {
            /* One zero block, then the end or a second zero block. */
            pos += BLOCK;
            if (pos == t->size) {
                break;
            }
            if ((st = read_at(t, pos, blk, BLOCK)) != ZUAR_OK) {
                break;
            }
            if (!all_zero(blk, BLOCK)) {
                st = ZUAR_E_MALFORMED;
            }
            break;
        }
        if (!zuar_tar_checksum_ok(blk)) {
            st = t->n == 0 && !pending_any(&m) && pos == 0 &&
                         zuar_tar_compressed(blk, BLOCK) != NULL
                     ? ZUAR_E_COMPRESSED
                     : ZUAR_E_MALFORMED;
            break;
        }
        if (blk[O_TYPEFLAG] == 'g' && pending_any(&m)) {
            st = ZUAR_E_MALFORMED;
            break;
        }
        if ((st = take_header(t, blk, &pos, &m)) != ZUAR_OK) {
            break;
        }
    }
    if (st == ZUAR_OK && pending_any(&m)) {
        st = ZUAR_E_MALFORMED; /* a record with no entry after it */
    }
    pending_clear(&m);
    return st;
}

/* ---- open, close, find ------------------------------------------------- */

zuar_status zuar_tar_open(zuar_tar **out, const unsigned char *mem,
                          size_t len, const char *path,
                          const zuar_limits *limits)
{
    zuar_tar *t;
    zuar_status st;

    if (out != NULL) {
        *out = NULL;
    }
    if (out == NULL || limits == NULL ||
        (path == NULL && mem == NULL && len > 0)) {
        return ZUAR_E_ARG;
    }
    t = calloc(1, sizeof *t);
    if (t == NULL) {
        return ZUAR_E_NOMEM;
    }
    t->limits = *limits;
    if (path != NULL) {
        zuar_off end;
        errno = 0;
        t->file = zuar_fopen(path, "rb");
        if (t->file == NULL) {
            int nomem = errno == ENOMEM;
            free(t);
            return nomem ? ZUAR_E_NOMEM : ZUAR_E_OPEN;
        }
        if (zuar_fseek(t->file, 0, SEEK_END) != 0 ||
            (end = zuar_ftell(t->file)) < 0) {
            zuar_tar_close(t);
            return ZUAR_E_READ;
        }
        t->in_size = (uint64_t)end;
    } else {
        static const unsigned char none[1] = {0};
        t->mem = mem != NULL ? mem : none;
        t->in_size = len;
    }
    t->size = t->in_size;
    /* An input that starts with a compressor's magic number and is not a
     * ustar, GNU or star header (one whose checksum holds and which has
     * their magic at offset 257, as zuar_detect() asks): gzip, zstd and lz4
     * are decoded (zuar_codec.h). A pre-POSIX header has nothing but its
     * checksum to tell it from compressed bytes, and the signed sum Go
     * accepts is met by chance often enough (a gzip of zeros did), so the
     * magic number wins over it. The rest are refused, unless the block's
     * checksum holds. */
    if (t->in_size > 0) {
        /* Zeroed although input_at() fills all k bytes or fails: GCC's
         * -fanalyzer follows its n == 0 return into k == BLOCK, which
         * cannot both hold (k >= 1 here), and reports the checksum's read
         * of head as uninitialised. */
        unsigned char head[BLOCK] = {0};
        size_t k = t->in_size < BLOCK ? (size_t)t->in_size : BLOCK;
        st = input_at(t, 0, head, k);
        if (st != ZUAR_OK) {
            zuar_tar_close(t);
            return st;
        }
        int sum_ok = k == BLOCK && zuar_tar_checksum_ok(head);
        if (!sum_ok || format_of(head) == FMT_V7) {
            t->outer = zuar_outer_detect(head, k);
        }
        if (t->outer != ZUAR_OUTER_NONE) {
            if ((st = outer_open(t)) != ZUAR_OK) {
                zuar_tar_close(t);
                return st;
            }
        } else if (!sum_ok && zuar_tar_compressed(head, k) != NULL) {
            zuar_tar_close(t);
            return ZUAR_E_COMPRESSED;
        }
    }
    st = walk(t);
    if (st != ZUAR_OK) {
        zuar_tar_close(t);
        return st;
    }
    *out = t;
    return ZUAR_OK;
}

void zuar_tar_close(zuar_tar *t)
{
    if (t == NULL) {
        return;
    }
    for (size_t i = 0; i < t->n; i++) {
        free(t->entries[i].name);
        free(t->entries[i].link);
    }
    free(t->entries);
    zuar_dstream_free(t->ds);
    if (t->file != NULL) {
        fclose(t->file);
    }
    free(t->buf);
    free(t->chunk);
    free(t);
}

size_t zuar_tar_count(const zuar_tar *t)
{
    return t == NULL ? 0 : t->n;
}

const zuar_tar_entry *zuar_tar_entry_at(const zuar_tar *t, size_t i)
{
    return t == NULL || i >= t->n ? NULL : &t->entries[i];
}

zuar_status zuar_tar_find(const zuar_tar *t, const char *name, size_t len,
                          size_t *index)
{
    size_t found = 0;

    if (t == NULL || index == NULL || (name == NULL && len > 0)) {
        return ZUAR_E_ARG;
    }
    for (size_t i = 0; i < t->n; i++) {
        const zuar_tar_entry *e = &t->entries[i];
        if (e->name_len == len && (len == 0 || memcmp(e->name, name, len) == 0)) {
            if (found++ == 0) {
                *index = i;
            }
        }
    }
    return found == 0 ? ZUAR_E_NO_MEMBER
                      : found == 1 ? ZUAR_OK : ZUAR_E_DUPLICATE;
}

zuar_status zuar_tar_check(const zuar_tar *t, size_t index)
{
    const zuar_tar_entry *e;
    if (t == NULL || index >= t->n) {
        return ZUAR_E_ARG;
    }
    e = &t->entries[index];
    if (e->sparse || e->type == ZUAR_TYPE_OTHER) {
        return ZUAR_E_UNSUPPORTED;
    }
    if ((double)e->size > t->limits.max_member) {
        return ZUAR_E_LIMIT_MEMBER;
    }
    return ZUAR_OK;
}

/* ---- stream ------------------------------------------------------------ */

zuar_status zuar_tar_member_data(zuar_tar *t, size_t index, uint64_t pos,
                                 unsigned char *dst, size_t n)
{
    const zuar_tar_entry *e;
    zuar_status st;

    if (t == NULL || index >= t->n || (dst == NULL && n > 0)) {
        return ZUAR_E_ARG;
    }
    e = &t->entries[index];
    if (e->type != ZUAR_TYPE_FILE || pos > e->size ||
        (uint64_t)n > e->size - pos) {
        return ZUAR_E_ARG;
    }
    /* Large reads go in IO_BUF steps, so a file that shrank stops near
     * where its bytes ran out. */
    while (n > 0) {
        size_t k = n < IO_BUF ? n : IO_BUF;
        if ((st = read_at(t, e->data_ofs + pos, dst, k)) != ZUAR_OK) {
            return st;
        }
        pos += k;
        dst += k;
        n -= k;
    }
    return ZUAR_OK;
}

zuar_status zuar_tar_stream(zuar_tar *t, size_t index, size_t chunk,
                            zuar_sink sink, void *ctx, uint64_t *delivered)
{
    const zuar_tar_entry *e;
    uint64_t pos = 0, done = 0;
    size_t cap, fill = 0;
    unsigned char *buf;
    zuar_status st;

    if (delivered != NULL) {
        *delivered = 0;
    }
    if (t == NULL || sink == NULL || delivered == NULL || index >= t->n) {
        return ZUAR_E_ARG;
    }
    if ((st = zuar_tar_check(t, index)) != ZUAR_OK) {
        return st;
    }
    e = &t->entries[index];
    if (e->type != ZUAR_TYPE_FILE || e->size == 0) {
        return ZUAR_OK;
    }
    /* One buffer: whole pieces of chunk bytes, or IO_BUF when the reader
     * chooses. */
    cap = chunk > 0 ? ((uint64_t)chunk < e->size ? chunk : (size_t)e->size)
                    : ((uint64_t)IO_BUF < e->size ? IO_BUF : (size_t)e->size);
    if (cap > t->chunk_cap) {
        unsigned char *p = malloc(cap);
        if (p == NULL) {
            return ZUAR_E_NOMEM;
        }
        free(t->chunk);
        t->chunk = p;
        t->chunk_cap = cap;
    }
    buf = t->chunk;
    while (pos < e->size) {
        size_t want = cap - fill;
        if ((uint64_t)want > e->size - pos) {
            want = (size_t)(e->size - pos);
        }
        /* Large chunks are read in IO_BUF steps, so a file that shrank
         * stops near where its bytes ran out. */
        if (want > IO_BUF) {
            want = IO_BUF;
        }
        st = zuar_tar_member_data(t, index, pos, buf + fill, want);
        if (st != ZUAR_OK) {
            break;
        }
        pos += want;
        fill += want;
        if (fill == cap || pos == e->size) {
            if (sink(ctx, buf, fill) != 0) {
                st = ZUAR_E_SINK;
                break;
            }
            done += fill;
            fill = 0;
        }
    }
    *delivered = done;
    return st;
}
