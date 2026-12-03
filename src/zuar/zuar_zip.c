/* See zuar_zip.h. No R headers. With zuar_zipw.c, one of the two files of
 * the package that include miniz.h, whose declarations must describe the
 * miniz in libzukomp.a: the build defines what zukomp's archive was built
 * with (MINIZ_NO_ZLIB_COMPATIBLE_NAMES).
 *
 * Specification: PKWARE's APPNOTE.TXT 6.3.10, cited by section; the extra
 * fields that carry times are Info-ZIP's extrafld.txt, as Go's archive/zip
 * reads them (the reference the tests compare with). */
#if !defined(_WIN32)
/* fseeko() and ftello(), with a 64-bit off_t on 32-bit Linux. */
#define _FILE_OFFSET_BITS 64
#define _POSIX_C_SOURCE 200809L
#endif

#include "zuar_zip.h"
#include "zuar_codec.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <miniz.h>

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

/* APPNOTE.TXT 4.3.7, 4.3.12: signatures and fixed header sizes. */
#define LOCAL_SIG 0x04034b50u
#define CENTRAL_SIG 0x02014b50u
#define LOCAL_SIZE 30u
#define CENTRAL_SIZE 46u
/* APPNOTE.TXT 4.4.4: general purpose bit flag. */
#define FLAG_ENCRYPTED 0x0001u
#define FLAG_PATCHED 0x0020u
#define FLAG_STRONG 0x0040u
/* APPNOTE.TXT 4.4.5: the methods read here, and WinZip AES (APPNOTE.TXT
 * 4.4.5 method 99, "AE-x encryption marker"). */
#define METHOD_STORED 0u
#define METHOD_DEFLATE 8u
#define METHOD_ZSTD 93u
#define METHOD_AES 99u
/* Input read from the archive per step of a stream. */
#define IO_BUF 65536u

struct zuar_zip {
    mz_zip_archive mz;
    int mz_live;
    const unsigned char *mem; /* the bytes of a memory archive */
    FILE *file;               /* the open file of a path archive */
    int io_error;             /* the file failed to seek or read */
    uint64_t size;            /* bytes in the archive */
    uint64_t cd_ofs;          /* where the central directory starts */
    zuar_limits limits;
    size_t n;
    zuar_zip_entry *entries;
    /* The stream's buffers, kept here so zuar_zip_close() frees them
     * whether or not a stream returned. */
    tinfl_decompressor *inflator;
    unsigned char *inbuf;   /* IO_BUF bytes */
    unsigned char *dict;    /* TINFL_LZ_DICT_SIZE bytes */
    unsigned char *chunk;   /* chunk_cap bytes */
    size_t chunk_cap;
    zuar_dstream *dstream;  /* a method 93 member's decoder, while it reads:
                               a sink that leaves by a jump leaves it here */
};

static uint32_t le16(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static uint32_t le32(const unsigned char *p)
{
    return le16(p) | (le16(p + 2) << 16);
}

static uint64_t le64(const unsigned char *p)
{
    return (uint64_t)le32(p) | ((uint64_t)le32(p + 4) << 32);
}

/* miniz's reader callback, and every read of this file's own. Reads past
 * the end of the archive come back short, which the callers treat as a
 * malformed archive; a failed seek or read of the file sets io_error.
 *
 * Offsets are from the start of the archive, which is not the start of the
 * bytes when something precedes it (a self-extracting stub) and the
 * archive's offsets do not count it: miniz then finds the end of central
 * directory record further on than the directory says, and takes the
 * difference off m_archive_size, as it does for its own file reader. The
 * same shift here gives memory and path archives the same reading. */
static size_t read_at(void *opaque, mz_uint64 ofs, void *buf, size_t n)
{
    zuar_zip *z = (zuar_zip *)opaque;
    uint64_t base = 0;
    size_t got;

    if (z->mz.m_archive_size > 0 && z->mz.m_archive_size < z->size) {
        base = z->size - z->mz.m_archive_size;
    }
    if (ofs >= z->size - base || n == 0) {
        return 0;
    }
    ofs += base;
    if (n > z->size - ofs) {
        n = (size_t)(z->size - ofs);
    }
    if (z->mem != NULL) {
        memcpy(buf, z->mem + ofs, n);
        return n;
    }
    if (zuar_fseek(z->file, (zuar_off)ofs, SEEK_SET) != 0) {
        z->io_error = 1;
        return 0;
    }
    got = fread(buf, 1, n, z->file);
    if (got < n && ferror(z->file)) {
        z->io_error = 1;
    }
    return got;
}

/* A short read: the file failed (ZUAR_E_READ), or the archive points past
 * its own end (ZUAR_E_MALFORMED). */
static zuar_status short_read(const zuar_zip *z)
{
    return z->io_error ? ZUAR_E_READ : ZUAR_E_MALFORMED;
}

static zuar_status from_miniz(const zuar_zip *z, mz_zip_error err)
{
    switch (err) {
    case MZ_ZIP_ALLOC_FAILED:
        return ZUAR_E_NOMEM;
    case MZ_ZIP_FILE_READ_FAILED:
        return short_read(z);
    case MZ_ZIP_UNSUPPORTED_ENCRYPTION:
        return ZUAR_E_ENCRYPTED;
    case MZ_ZIP_UNSUPPORTED_MULTIDISK:
    case MZ_ZIP_UNSUPPORTED_CDIR_SIZE:
    case MZ_ZIP_UNSUPPORTED_FEATURE:
    case MZ_ZIP_UNSUPPORTED_METHOD:
    case MZ_ZIP_ARCHIVE_TOO_LARGE:
        return ZUAR_E_UNSUPPORTED;
    default:
        return ZUAR_E_MALFORMED;
    }
}

/* ---- names ------------------------------------------------------------ */

int zuar_utf8_valid(const unsigned char *s, size_t n)
{
    size_t i = 0;

    if (s == NULL) {
        return n == 0;
    }
    while (i < n) {
        unsigned c = s[i];
        size_t need;
        uint32_t cp, min;

        if (c < 0x80) {
            i++;
            continue;
        } else if (c >= 0xc2 && c <= 0xdf) {
            need = 1;
            cp = c & 0x1f;
            min = 0x80;
        } else if (c >= 0xe0 && c <= 0xef) {
            need = 2;
            cp = c & 0x0f;
            min = 0x800;
        } else if (c >= 0xf0 && c <= 0xf4) {
            need = 3;
            cp = c & 0x07;
            min = 0x10000;
        } else {
            return 0;
        }
        if (n - i - 1 < need) {
            return 0;
        }
        for (size_t k = 1; k <= need; k++) {
            unsigned b = s[i + k];
            if ((b & 0xc0) != 0x80) {
                return 0;
            }
            cp = (cp << 6) | (b & 0x3f);
        }
        if (cp < min || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)) {
            return 0;
        }
        i += need + 1;
    }
    return 1;
}

/* IBM code page 437, bytes 0x80 to 0xff, as Unicode code points (the
 * Unicode Consortium's mapping, VENDORS/MICSFT/PC/CP437.TXT). Bytes below
 * 0x80 are ASCII. */
static const uint16_t cp437_high[128] = {
    0x00c7, 0x00fc, 0x00e9, 0x00e2, 0x00e4, 0x00e0, 0x00e5, 0x00e7,
    0x00ea, 0x00eb, 0x00e8, 0x00ef, 0x00ee, 0x00ec, 0x00c4, 0x00c5,
    0x00c9, 0x00e6, 0x00c6, 0x00f4, 0x00f6, 0x00f2, 0x00fb, 0x00f9,
    0x00ff, 0x00d6, 0x00dc, 0x00a2, 0x00a3, 0x00a5, 0x20a7, 0x0192,
    0x00e1, 0x00ed, 0x00f3, 0x00fa, 0x00f1, 0x00d1, 0x00aa, 0x00ba,
    0x00bf, 0x2310, 0x00ac, 0x00bd, 0x00bc, 0x00a1, 0x00ab, 0x00bb,
    0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x2561, 0x2562, 0x2556,
    0x2555, 0x2563, 0x2551, 0x2557, 0x255d, 0x255c, 0x255b, 0x2510,
    0x2514, 0x2534, 0x252c, 0x251c, 0x2500, 0x253c, 0x255e, 0x255f,
    0x255a, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256c, 0x2567,
    0x2568, 0x2564, 0x2565, 0x2559, 0x2558, 0x2552, 0x2553, 0x256b,
    0x256a, 0x2518, 0x250c, 0x2588, 0x2584, 0x258c, 0x2590, 0x2580,
    0x03b1, 0x00df, 0x0393, 0x03c0, 0x03a3, 0x03c3, 0x00b5, 0x03c4,
    0x03a6, 0x0398, 0x03a9, 0x03b4, 0x221e, 0x03c6, 0x03b5, 0x2229,
    0x2261, 0x00b1, 0x2265, 0x2264, 0x2320, 0x2321, 0x00f7, 0x2248,
    0x00b0, 0x2219, 0x00b7, 0x221a, 0x207f, 0x00b2, 0x25a0, 0x00a0};

size_t zuar_cp437_to_utf8(const unsigned char *s, size_t n, char *out)
{
    size_t o = 0;

    for (size_t i = 0; i < n; i++) {
        unsigned cp = s[i] < 0x80 ? s[i] : cp437_high[s[i] - 0x80];
        if (cp < 0x80) {
            out[o++] = (char)cp;
        } else if (cp < 0x800) {
            out[o++] = (char)(0xc0 | (cp >> 6));
            out[o++] = (char)(0x80 | (cp & 0x3f));
        } else {
            out[o++] = (char)(0xe0 | (cp >> 12));
            out[o++] = (char)(0x80 | ((cp >> 6) & 0x3f));
            out[o++] = (char)(0x80 | (cp & 0x3f));
        }
    }
    return o;
}

/* ---- times ------------------------------------------------------------ */

/* Days from 1970-01-01 to y-m-d in the proleptic Gregorian calendar
 * (Howard Hinnant's days_from_civil), for 1 <= m <= 12. */
static int64_t days_from_civil(int64_t y, unsigned m, int64_t d)
{
    int64_t era, yoe, doy, doe;

    y -= m <= 2;
    era = (y >= 0 ? y : y - 399) / 400;
    yoe = y - era * 400;
    doy = (153 * (int64_t)(m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

double zuar_dos_time(unsigned dos_date, unsigned dos_time)
{
    /* APPNOTE.TXT 4.4.6, the MS-DOS layout: date bits 9-15 years since
     * 1980, 5-8 month, 0-4 day; time bits 11-15 hour, 5-10 minute, 0-4
     * seconds / 2. A month of 0 or past 12, or a day of 0, is carried over
     * as Go's time.Date carries it, so 0/0 reads as 1979-11-30. */
    int64_t year = 1980 + (int64_t)((dos_date >> 9) & 0x7f);
    int64_t month0 = (int64_t)((dos_date >> 5) & 0x0f) - 1;
    int64_t day = (int64_t)(dos_date & 0x1f);
    int64_t secs = (int64_t)((dos_time >> 11) & 0x1f) * 3600 +
                   (int64_t)((dos_time >> 5) & 0x3f) * 60 +
                   (int64_t)(dos_time & 0x1f) * 2;
    int64_t carry = month0 >= 0 ? month0 / 12 : -((11 - month0) / 12);

    year += carry;
    month0 -= carry * 12;
    return (double)((days_from_civil(year, (unsigned)month0 + 1, 1) + day -
                     1) * 86400 + secs);
}

double zuar_extra_mtime(const unsigned char *extra, size_t len, int *found)
{
    double mtime = 0;
    size_t i = 0;

    *found = 0;
    while (extra != NULL && len - i >= 4) {
        uint32_t tag = le16(extra + i);
        size_t size = le16(extra + i + 2);
        const unsigned char *f = extra + i + 4;

        if (size > len - i - 4) {
            break;
        }
        i += 4 + size;
        if (tag == 0x000a) {
            /* NTFS: 4 reserved bytes, then attributes as tag, size; tag 1
             * of size 24 holds mtime, atime, ctime in 100 ns ticks since
             * 1601-01-01 UTC. */
            size_t j = 4;
            while (size >= 4 && size - j >= 4) {
                uint32_t atag = le16(f + j);
                size_t asize = le16(f + j + 2);
                if (asize > size - j - 4) {
                    break;
                }
                if (atag == 1 && asize == 24) {
                    uint64_t ticks = le64(f + j + 4);
                    /* 11644473600 s from 1601 to 1970. */
                    mtime = (double)(int64_t)(ticks / 10000000u) -
                            11644473600.0 +
                            (double)(ticks % 10000000u) / 1e7;
                    *found = 1;
                }
                j += 4 + asize;
            }
        } else if (tag == 0x000d || tag == 0x5855) {
            /* PKWARE Unix and Info-ZIP Unix (type 1): atime, then mtime,
             * 4 bytes each, seconds since 1970 UTC. */
            if (size >= 8) {
                mtime = (double)le32(f + 4);
                *found = 1;
            }
        } else if (tag == 0x5455) {
            /* Extended timestamp: a flags byte, bit 0 saying mtime follows
             * as 4 bytes of seconds since 1970 UTC, read unsigned as Go
             * reads it. */
            if (size >= 5 && (f[0] & 1)) {
                mtime = (double)le32(f + 1);
                *found = 1;
            }
        }
    }
    return mtime;
}

/* ---- types ------------------------------------------------------------ */

/* As Go's FileHeader.Mode(): the Unix mode bits for archives made on Unix
 * or macOS, the MS-DOS directory attribute for FAT, NTFS and VFAT, and a
 * name ending in '/' for any (APPNOTE.TXT 4.4.2, 4.4.15, 4.4.17). */
static zuar_entry_type entry_type(uint32_t made_by, uint32_t external,
                                  const char *name, size_t len)
{
    unsigned host = (made_by >> 8) & 0xff;
    zuar_entry_type type = ZUAR_TYPE_FILE;

    if (host == 3 || host == 19) {
        uint32_t fmt = (external >> 16) & 0170000u;
        if (fmt == 0040000u) {
            type = ZUAR_TYPE_DIR;
        } else if (fmt == 0120000u) {
            type = ZUAR_TYPE_SYMLINK;
        }
    } else if (host == 0 || host == 11 || host == 14) {
        if (external & 0x10u) {
            type = ZUAR_TYPE_DIR;
        }
    }
    if (len > 0 && name[len - 1] == '/') {
        type = ZUAR_TYPE_DIR;
    }
    return type;
}

/* ---- open ------------------------------------------------------------- */

static int by_offset(const void *a, const void *b)
{
    const zuar_zip_entry *x = *(const zuar_zip_entry *const *)a;
    const zuar_zip_entry *y = *(const zuar_zip_entry *const *)b;
    return x->header_ofs < y->header_ofs ? -1
                                         : x->header_ofs > y->header_ofs;
}

/* Every member lies before the central directory, and none overlaps the
 * next: its local header and its compressed bytes end before the next
 * local header starts (APPNOTE.TXT 4.3.6). The local name and extra
 * lengths are not known until the member is read, so the check here is
 * the fixed header and the compressed size; zuar_zip_stream() checks the
 * rest against end_ofs. */
static zuar_status check_layout(zuar_zip *z)
{
    zuar_zip_entry **order;
    zuar_status st = ZUAR_OK;

    if (z->n == 0) {
        return ZUAR_OK;
    }
    order = malloc(z->n * sizeof *order);
    if (order == NULL) {
        return ZUAR_E_NOMEM;
    }
    for (size_t i = 0; i < z->n; i++) {
        order[i] = &z->entries[i];
    }
    qsort(order, z->n, sizeof *order, by_offset);
    for (size_t i = 0; i < z->n && st == ZUAR_OK; i++) {
        zuar_zip_entry *e = order[i];
        uint64_t end = i + 1 < z->n ? order[i + 1]->header_ofs : z->cd_ofs;
        if (end > z->cd_ofs || e->header_ofs > end ||
            end - e->header_ofs < LOCAL_SIZE ||
            e->compressed > end - e->header_ofs - LOCAL_SIZE) {
            st = ZUAR_E_MALFORMED;
        }
        e->end_ofs = end;
    }
    free(order);
    return st;
}

static zuar_status load_entry(zuar_zip *z, mz_uint i, unsigned char *buf,
                              uint64_t *total)
{
    mz_zip_archive_file_stat stat;
    zuar_zip_entry *e = &z->entries[i];
    size_t name_len, extra_len;
    const unsigned char *name;
    int found = 0;
    double mtime;

    if (!mz_zip_reader_file_stat(&z->mz, i, &stat)) {
        return from_miniz(z, mz_zip_get_last_error(&z->mz));
    }
    /* miniz has walked this header; read it again for the fields its stat
     * does not carry: the stored name in full, the MS-DOS time, the extra
     * fields. */
    if (read_at(z, z->cd_ofs + stat.m_central_dir_ofs, buf, CENTRAL_SIZE) !=
        CENTRAL_SIZE) {
        return short_read(z);
    }
    if (le32(buf) != CENTRAL_SIG) {
        return ZUAR_E_MALFORMED;
    }
    name_len = le16(buf + 28);
    extra_len = le16(buf + 30);
    if (read_at(z, z->cd_ofs + stat.m_central_dir_ofs + CENTRAL_SIZE,
                buf + CENTRAL_SIZE, name_len + extra_len) !=
        name_len + extra_len) {
        return short_read(z);
    }
    name = buf + CENTRAL_SIZE;

    e->stored_len = name_len;
    if ((double)name_len > z->limits.max_name) {
        return ZUAR_E_LIMIT_NAME;
    }
    if (memchr(name, 0, name_len) != NULL) {
        return ZUAR_E_NAME;
    }
    /* Names are UTF-8 when they are well-formed UTF-8, whether or not the
     * writer set flag bit 11 (APPNOTE.TXT 4.4.4, appendix D.2), and IBM
     * code page 437 otherwise (appendix D.1). */
    e->name = malloc(3 * name_len + 1);
    if (e->name == NULL) {
        return ZUAR_E_NOMEM;
    }
    if (zuar_utf8_valid(name, name_len)) {
        memcpy(e->name, name, name_len);
        e->name_len = name_len;
    } else {
        e->name_len = zuar_cp437_to_utf8(name, name_len, e->name);
    }
    e->name[e->name_len] = '\0';

    e->size = stat.m_uncomp_size;
    e->compressed = stat.m_comp_size;
    e->header_ofs = stat.m_local_header_ofs;
    e->crc = stat.m_crc32;
    e->method = stat.m_method;
    e->flags = stat.m_bit_flag;
    e->encrypted = (e->flags & (FLAG_ENCRYPTED | FLAG_STRONG)) != 0 ||
                   e->method == METHOD_AES;
    e->type = entry_type(le16(buf + 4), le32(buf + 38), e->name,
                         e->name_len);
    mtime = zuar_extra_mtime(buf + CENTRAL_SIZE + name_len, extra_len,
                             &found);
    e->mtime = found ? mtime : zuar_dos_time(le16(buf + 14), le16(buf + 12));

    *total = e->size > UINT64_MAX - *total ? UINT64_MAX : *total + e->size;
    if ((double)*total > z->limits.max_total) {
        return ZUAR_E_LIMIT_TOTAL;
    }
    return ZUAR_OK;
}

static zuar_status load(zuar_zip *z)
{
    unsigned char *buf;
    uint64_t total = 0;
    zuar_status st = ZUAR_OK;

    mz_zip_zero_struct(&z->mz);
    z->mz.m_pRead = read_at;
    z->mz.m_pIO_opaque = z;
    /* A user reader for memory and path alike, so both read the same
     * offsets: miniz's own memory reader does not shift past a prefix,
     * its file reader does, and read_at() does for both. */
    if (!mz_zip_reader_init(&z->mz, z->size,
                            MZ_ZIP_FLAG_DO_NOT_SORT_CENTRAL_DIRECTORY)) {
        return from_miniz(z, mz_zip_get_last_error(&z->mz));
    }
    z->mz_live = 1;
    z->n = mz_zip_reader_get_num_files(&z->mz);
    if ((double)z->n > z->limits.max_entries) {
        return ZUAR_E_LIMIT_ENTRIES;
    }
    z->cd_ofs = z->mz.m_central_directory_file_ofs;
    z->entries = calloc(z->n > 0 ? z->n : 1, sizeof *z->entries);
    /* A central directory header, the longest name and the longest extra
     * field (16-bit lengths, APPNOTE.TXT 4.3.12). */
    buf = malloc(CENTRAL_SIZE + 2 * 65535u);
    if (z->entries == NULL || buf == NULL) {
        free(buf);
        return ZUAR_E_NOMEM;
    }
    for (mz_uint i = 0; i < z->n && st == ZUAR_OK; i++) {
        st = load_entry(z, i, buf, &total);
    }
    free(buf);
    return st == ZUAR_OK ? check_layout(z) : st;
}

zuar_status zuar_zip_open(zuar_zip **out, const unsigned char *mem,
                          size_t len, const char *path,
                          const zuar_limits *limits)
{
    zuar_zip *z;
    zuar_status st;

    if (out != NULL) {
        *out = NULL;
    }
    if (out == NULL || limits == NULL ||
        (path == NULL && mem == NULL && len > 0)) {
        return ZUAR_E_ARG;
    }
    z = calloc(1, sizeof *z);
    if (z == NULL) {
        return ZUAR_E_NOMEM;
    }
    z->limits = *limits;
    if (path != NULL) {
        zuar_off end;
        errno = 0;
        z->file = fopen(path, "rb");
        if (z->file == NULL) {
            /* fopen() allocates; a failed allocation is not a missing
             * file. */
            int nomem = errno == ENOMEM;
            free(z);
            return nomem ? ZUAR_E_NOMEM : ZUAR_E_OPEN;
        }
        if (zuar_fseek(z->file, 0, SEEK_END) != 0 ||
            (end = zuar_ftell(z->file)) < 0) {
            zuar_zip_close(z);
            return ZUAR_E_READ;
        }
        z->size = (uint64_t)end;
    } else {
        /* An empty memory archive has no bytes to point at; miniz is
         * never asked to read one. */
        static const unsigned char none[1] = {0};
        z->mem = mem != NULL ? mem : none;
        z->size = len;
    }
    st = load(z);
    if (st != ZUAR_OK) {
        zuar_zip_close(z);
        return st;
    }
    *out = z;
    return ZUAR_OK;
}

void zuar_zip_close(zuar_zip *z)
{
    if (z == NULL) {
        return;
    }
    if (z->mz_live) {
        mz_zip_reader_end(&z->mz);
    }
    if (z->entries != NULL) {
        for (size_t i = 0; i < z->n; i++) {
            free(z->entries[i].name);
        }
        free(z->entries);
    }
    zuar_dstream_free(z->dstream);
    if (z->file != NULL) {
        fclose(z->file);
    }
    free(z->inflator);
    free(z->inbuf);
    free(z->dict);
    free(z->chunk);
    free(z);
}

size_t zuar_zip_count(const zuar_zip *z)
{
    return z == NULL ? 0 : z->n;
}

const zuar_zip_entry *zuar_zip_entry_at(const zuar_zip *z, size_t i)
{
    return z == NULL || i >= z->n ? NULL : &z->entries[i];
}

zuar_status zuar_zip_find(const zuar_zip *z, const char *name, size_t len,
                          size_t *index)
{
    size_t hits = 0;

    if (z == NULL || index == NULL || (name == NULL && len > 0)) {
        return ZUAR_E_ARG;
    }
    for (size_t i = 0; i < z->n; i++) {
        const zuar_zip_entry *e = &z->entries[i];
        if (e->name_len == len && memcmp(e->name, name, len) == 0) {
            if (hits++ == 0) {
                *index = i;
            }
        }
    }
    return hits == 0 ? ZUAR_E_NO_MEMBER
                     : hits == 1 ? ZUAR_OK : ZUAR_E_DUPLICATE;
}

zuar_status zuar_zip_check(const zuar_zip *z, size_t index)
{
    const zuar_zip_entry *e;

    if (z == NULL || index >= z->n) {
        return ZUAR_E_ARG;
    }
    e = &z->entries[index];
    if (e->encrypted) {
        return ZUAR_E_ENCRYPTED;
    }
    if ((e->flags & FLAG_PATCHED) ||
        (e->method != METHOD_STORED && e->method != METHOD_DEFLATE &&
         e->method != METHOD_ZSTD)) {
        return ZUAR_E_UNSUPPORTED;
    }
    if ((double)e->size > z->limits.max_member) {
        return ZUAR_E_LIMIT_MEMBER;
    }
    /* A stored member's two sizes are one (APPNOTE.TXT 4.4.5 method 0),
     * and no member inflates to something out of nothing. */
    if ((e->method == METHOD_STORED && e->size != e->compressed) ||
        (e->size > 0 && e->compressed == 0)) {
        return ZUAR_E_MALFORMED;
    }
    if (e->size > 0 &&
        (double)e->size / (double)e->compressed > z->limits.max_ratio) {
        return ZUAR_E_LIMIT_RATIO;
    }
    return ZUAR_OK;
}

/* ---- stream ----------------------------------------------------------- */

/* The pieces handed to the sink. With a chunk, every piece but the last
 * is exactly chunk bytes, and the last, short one is handed over by
 * out_flush() only once the member is known to be whole. The buffer holds
 * cap bytes: chunk, or the member's declared size when that is smaller,
 * in which case it never fills to a whole chunk and holds the member until
 * out_flush(). */
typedef struct {
    zuar_sink sink;
    void *ctx;
    unsigned char *buf; /* NULL when each piece goes straight to the sink */
    size_t chunk, cap, len;
    uint64_t delivered;
} out_queue;

static zuar_status out_put(out_queue *q, const unsigned char *p, size_t n)
{
    if (q->buf == NULL) {
        if (n > 0 && q->sink(q->ctx, p, n) != 0) {
            return ZUAR_E_SINK;
        }
        q->delivered += n;
        return ZUAR_OK;
    }
    while (n > 0) {
        size_t k = q->cap - q->len < n ? q->cap - q->len : n;
        if (k == 0) {
            /* More than the declared size: the callers refuse that before
             * it gets here, but never write past the buffer. */
            return ZUAR_E_MALFORMED;
        }
        memcpy(q->buf + q->len, p, k);
        q->len += k;
        p += k;
        n -= k;
        if (q->len == q->chunk) {
            if (q->sink(q->ctx, q->buf, q->len) != 0) {
                return ZUAR_E_SINK;
            }
            q->delivered += q->len;
            q->len = 0;
        }
    }
    return ZUAR_OK;
}

static int out_flush(out_queue *q)
{
    if (q->buf != NULL && q->len > 0) {
        if (q->sink(q->ctx, q->buf, q->len) != 0) {
            return 1;
        }
        q->delivered += q->len;
        q->len = 0;
    }
    return 0;
}

static zuar_status copy_stored(zuar_zip *z, uint64_t ofs, uint64_t n,
                               out_queue *q, uint32_t *crc, uint64_t *total)
{
    while (n > 0) {
        size_t k = n < IO_BUF ? (size_t)n : IO_BUF;
        if (read_at(z, ofs, z->inbuf, k) != k) {
            return short_read(z);
        }
        zuar_status st;
        *crc = (uint32_t)mz_crc32(*crc, z->inbuf, k);
        *total += k;
        if ((st = out_put(q, z->inbuf, k)) != ZUAR_OK) {
            return st;
        }
        ofs += k;
        n -= k;
    }
    return ZUAR_OK;
}

/* Raw DEFLATE (RFC 1951) through tinfl, into a TINFL_LZ_DICT_SIZE ring
 * buffer, each piece of output passed on before the ring wraps over it.
 * Output past the declared size is refused before it is passed on. */
static zuar_status inflate_member(zuar_zip *z, uint64_t ofs, uint64_t n,
                                  uint64_t size, out_queue *q, uint32_t *crc,
                                  uint64_t *total)
{
    size_t in_avail = 0, in_pos = 0, dict_pos = 0;

    tinfl_init(z->inflator);
    for (;;) {
        size_t in_n, out_n;
        tinfl_status status;

        if (in_avail == 0 && n > 0) {
            size_t k = n < IO_BUF ? (size_t)n : IO_BUF;
            if (read_at(z, ofs, z->inbuf, k) != k) {
                return short_read(z);
            }
            ofs += k;
            n -= k;
            in_avail = k;
            in_pos = 0;
        }
        in_n = in_avail;
        out_n = TINFL_LZ_DICT_SIZE - dict_pos;
        status = tinfl_decompress(z->inflator, z->inbuf + in_pos, &in_n,
                                  z->dict, z->dict + dict_pos, &out_n,
                                  n > 0 ? TINFL_FLAG_HAS_MORE_INPUT : 0);
        in_pos += in_n;
        in_avail -= in_n;
        if (out_n > 0) {
            zuar_status st;
            if (out_n > size - *total) {
                return ZUAR_E_MALFORMED;
            }
            *crc = (uint32_t)mz_crc32(*crc, z->dict + dict_pos, out_n);
            *total += out_n;
            if ((st = out_put(q, z->dict + dict_pos, out_n)) != ZUAR_OK) {
                return st;
            }
            dict_pos = (dict_pos + out_n) & (TINFL_LZ_DICT_SIZE - 1);
        }
        if (status == TINFL_STATUS_DONE) {
            return ZUAR_OK;
        }
        /* Corrupt data, or input that ran out before the final block
         * (TINFL_STATUS_FAILED_CANNOT_MAKE_PROGRESS once nothing more is
         * coming). */
        if (status < 0) {
            return ZUAR_E_MALFORMED;
        }
        if (in_n == 0 && out_n == 0 && in_avail == 0 && n == 0) {
            return ZUAR_E_MALFORMED;
        }
    }
}

/* zuar_read_fn over the archive, for the zstd decoder. */
static zuar_status zip_input(void *ctx, uint64_t ofs, unsigned char *dst,
                             size_t n)
{
    zuar_zip *z = ctx;
    return read_at(z, ofs, dst, n) == n ? ZUAR_OK : short_read(z);
}

/* Zstandard (APPNOTE.TXT 4.4.5 method 93; RFC 8878) through zukomp: one or
 * more frames filling the member's compressed bytes exactly. The decoder
 * stops one byte past the declared size, which is refused before it is
 * passed on, as for DEFLATE. */
static zuar_status zstd_member(zuar_zip *z, uint64_t ofs, uint64_t n,
                               uint64_t size, out_queue *q, uint32_t *crc,
                               uint64_t *total)
{
    zuar_dstream_bounds bounds;
    zuar_dstream *d = NULL;
    zuar_status st;

    bounds.cap = size;
    bounds.cap_status = ZUAR_E_MALFORMED;
    bounds.max_ratio = 0;
    /* A cap of 0 is none: the check against the size below covers an
     * empty member. */
    st = zuar_dstream_new(&d, ZUAR_CODEC_ZIP_ZSTD, zip_input, z, ofs, n,
                          &bounds);
    if (st != ZUAR_OK) {
        return st;
    }
    z->dstream = d;
    for (;;) {
        size_t got;
        st = zuar_dstream_read(d, z->dict, TINFL_LZ_DICT_SIZE, &got);
        if (st != ZUAR_OK) {
            break;
        }
        if (got > size - *total) {
            st = ZUAR_E_MALFORMED;
            break;
        }
        if (got > 0) {
            *crc = (uint32_t)mz_crc32(*crc, z->dict, got);
            *total += got;
            if ((st = out_put(q, z->dict, got)) != ZUAR_OK) {
                break;
            }
        }
        if (got < TINFL_LZ_DICT_SIZE) {
            break;
        }
    }
    z->dstream = NULL;
    zuar_dstream_free(d);
    /* A frame's own content checksum that fails is corrupt data: _crc
     * stays the ZIP's CRC-32, which is checked after every byte has been
     * handed over, and the failing frame's last bytes never are. */
    return st == ZUAR_E_CRC ? ZUAR_E_MALFORMED : st;
}

static zuar_status stream_buffers(zuar_zip *z, size_t cap)
{
    if (z->inbuf == NULL && (z->inbuf = malloc(IO_BUF)) == NULL) {
        return ZUAR_E_NOMEM;
    }
    if (z->dict == NULL &&
        (z->dict = malloc(TINFL_LZ_DICT_SIZE)) == NULL) {
        return ZUAR_E_NOMEM;
    }
    if (z->inflator == NULL &&
        (z->inflator = malloc(sizeof *z->inflator)) == NULL) {
        return ZUAR_E_NOMEM;
    }
    if (cap > z->chunk_cap) {
        unsigned char *p = malloc(cap);
        if (p == NULL) {
            return ZUAR_E_NOMEM;
        }
        free(z->chunk);
        z->chunk = p;
        z->chunk_cap = cap;
    }
    return ZUAR_OK;
}

zuar_status zuar_zip_stream(zuar_zip *z, size_t index, size_t chunk,
                            zuar_sink sink, void *ctx, uint64_t *delivered)
{
    unsigned char local[LOCAL_SIZE];
    const zuar_zip_entry *e;
    out_queue q;
    uint64_t data_ofs, total = 0;
    uint32_t crc = 0;
    zuar_status st;

    if (delivered != NULL) {
        *delivered = 0;
    }
    if (z == NULL || sink == NULL || delivered == NULL || index >= z->n) {
        return ZUAR_E_ARG;
    }
    st = zuar_zip_check(z, index);
    if (st != ZUAR_OK) {
        return st;
    }
    e = &z->entries[index];

    /* APPNOTE.TXT 4.3.7: the local header, whose own name and extra
     * lengths say where the member's bytes start. */
    if (read_at(z, e->header_ofs, local, LOCAL_SIZE) != LOCAL_SIZE) {
        return short_read(z);
    }
    if (le32(local) != LOCAL_SIG) {
        return ZUAR_E_MALFORMED;
    }
    data_ofs = e->header_ofs + LOCAL_SIZE + le16(local + 26) +
               le16(local + 28);
    if (data_ofs > e->end_ofs || e->compressed > e->end_ofs - data_ofs) {
        return ZUAR_E_MALFORMED;
    }

    memset(&q, 0, sizeof q);
    q.sink = sink;
    q.ctx = ctx;
    if (chunk > 0) {
        q.chunk = chunk;
        q.cap = (uint64_t)chunk < e->size ? chunk : (size_t)e->size;
        if (q.cap == 0) {
            q.cap = 1;
        }
    }
    st = stream_buffers(z, q.cap);
    if (st == ZUAR_OK) {
        q.buf = chunk > 0 ? z->chunk : NULL;
        if (e->method == METHOD_STORED) {
            st = copy_stored(z, data_ofs, e->compressed, &q, &crc, &total);
        } else if (e->method == METHOD_ZSTD) {
            st = zstd_member(z, data_ofs, e->compressed, e->size, &q, &crc,
                             &total);
        } else {
            st = inflate_member(z, data_ofs, e->compressed, e->size, &q,
                                &crc, &total);
        }
    }
    /* A member that ends short of its declared size, or is refused once
     * it reaches it, is refused before the last, short chunk is handed
     * over: only a complete member ends in a short chunk. A member smaller
     * than the chunk is all one short chunk, held until here. */
    if (st == ZUAR_OK && total != e->size) {
        st = ZUAR_E_MALFORMED;
    }
    if (st == ZUAR_OK && out_flush(&q)) {
        st = ZUAR_E_SINK;
    }
    *delivered = q.delivered;
    if (st != ZUAR_OK) {
        return st;
    }
    return crc == e->crc ? ZUAR_OK : ZUAR_E_CRC;
}

const char *zuar_zip_miniz_version(void)
{
    return mz_version();
}

const char *zuar_zip_miniz_header_version(void)
{
    return MZ_VERSION;
}
