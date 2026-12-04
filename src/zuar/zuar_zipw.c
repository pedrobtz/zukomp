/* See zuar_zipw.h. No R headers. With zuar_zip.c, one of the two files of
 * the package that include miniz.h; the build defines what zukomp's
 * archive was built with (MINIZ_NO_ZLIB_COMPATIBLE_NAMES), and nothing
 * that removes the writer (MINIZ_NO_ARCHIVE_WRITING_APIS, MINIZ_NO_STDIO,
 * MINIZ_NO_TIME), as pedrobtz/zukomp#174 requires of a consumer. */
#if !defined(_WIN32)
/* fseeko(), with a 64-bit off_t on 32-bit Linux. */
#define _FILE_OFFSET_BITS 64
#define _POSIX_C_SOURCE 200809L
#endif

#include "zuar_zipw.h"
#include "zuar_fs.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <miniz.h>

#if defined(_WIN32)
typedef __int64 zuar_off;
#define zuar_fseek _fseeki64
#else
#include <sys/types.h>
typedef off_t zuar_off;
#define zuar_fseek fseeko
#endif

/* APPNOTE.TXT 4.3.7, 4.3.12, 4.3.14, 4.3.15, 4.3.16, 4.5.3: fixed sizes. */
#define LOCAL_SIZE 30u
#define CENTRAL_SIZE 46u
#define END_SIZE 22u
#define END64_SIZE 56u
#define LOCATOR64_SIZE 20u
/* The largest ZIP64 extra field miniz writes: in a local header, the two
 * sizes and the offset (4 + 24); in the central directory, the same. */
#define ZIP64_EXTRA_MAX 28u
/* Room miniz itself keeps when it guesses whether an archive will outgrow
 * 32 bits (its "bail early" test in mz_zip_writer_add_read_buf_callback),
 * so that this file's answer is never smaller than miniz's. */
#define MINIZ_SLACK 1040u
#define TICK_BYTES ((uint64_t)1 << 23)

/* Every block miniz allocates through the writer, in a list, so that
 * zuar_zipw_close() frees what a jump out of miniz left behind. The union
 * keeps the payload as aligned as malloc() would. */
typedef union block {
    struct {
        union block *prev, *next;
    } link;
    long double align_ld;
    long long align_ll;
    void *align_p;
} block;

struct zuar_zipw {
    mz_zip_archive mz;
    int mz_live;
    int zip64;
    FILE *out;       /* the archive */
    uint64_t pos;    /* where the next fwrite() lands */
    int io_error;    /* writing the archive failed */
    FILE *src;       /* the member being added */
    uint64_t left;   /* bytes of src still expected */
    uint64_t got;    /* bytes of src read */
    int src_error;   /* reading src failed */
    int src_longer;  /* src held more than its size */
    uint64_t since;  /* bytes since the last tick */
    char *name;      /* the member name, NUL-terminated for miniz */
    block *blocks;
    int nomem;
    zuar_tick tick;
    void *tick_ctx;
};

static void *w_alloc(void *opaque, size_t items, size_t size)
{
    zuar_zipw *w = (zuar_zipw *)opaque;
    block *b;

    if (size != 0 && items > ((size_t)-1 - sizeof(block)) / size) {
        w->nomem = 1;
        return NULL;
    }
    b = malloc(sizeof(block) + items * size);
    if (b == NULL) {
        w->nomem = 1;
        return NULL;
    }
    b->link.prev = NULL;
    b->link.next = w->blocks;
    if (w->blocks != NULL) {
        w->blocks->link.prev = b;
    }
    w->blocks = b;
    return b + 1;
}

static void w_free(void *opaque, void *address)
{
    zuar_zipw *w = (zuar_zipw *)opaque;
    block *b;

    if (address == NULL) {
        return;
    }
    b = (block *)address - 1;
    if (b->link.prev != NULL) {
        b->link.prev->link.next = b->link.next;
    } else {
        w->blocks = b->link.next;
    }
    if (b->link.next != NULL) {
        b->link.next->link.prev = b->link.prev;
    }
    free(b);
}

static void *w_realloc(void *opaque, void *address, size_t items,
                       size_t size)
{
    zuar_zipw *w = (zuar_zipw *)opaque;
    block *b, *nb, *prev, *next;

    if (address == NULL) {
        return w_alloc(opaque, items, size);
    }
    if (size != 0 && items > ((size_t)-1 - sizeof(block)) / size) {
        w->nomem = 1;
        return NULL;
    }
    b = (block *)address - 1;
    prev = b->link.prev;
    next = b->link.next;
    nb = realloc(b, sizeof(block) + items * size);
    if (nb == NULL) {
        /* b is untouched and still in the list. */
        w->nomem = 1;
        return NULL;
    }
    if (prev != NULL) {
        prev->link.next = nb;
    } else {
        w->blocks = nb;
    }
    if (next != NULL) {
        next->link.prev = nb;
    }
    return nb + 1;
}

/* miniz's output callback. With MZ_ZIP_FLAG_WRITE_HEADER_SET_SIZE miniz
 * goes back to rewrite each local header, so a write may land before the
 * end. */
static size_t w_write(void *opaque, mz_uint64 ofs, const void *buf,
                      size_t n)
{
    zuar_zipw *w = (zuar_zipw *)opaque;
    size_t put;

    if (n == 0) {
        return 0;
    }
    if (ofs != w->pos) {
        if ((uint64_t)ofs > (uint64_t)INT64_MAX ||
            zuar_fseek(w->out, (zuar_off)ofs, SEEK_SET) != 0) {
            w->io_error = 1;
            return 0;
        }
        w->pos = ofs;
    }
    put = fwrite(buf, 1, n, w->out);
    w->pos += put;
    if (put != n) {
        w->io_error = 1;
    }
    return put;
}

/* miniz's input callback: the member's bytes, read in order, never more
 * than its size; a source longer than that is noted, not read. */
static size_t w_read(void *opaque, mz_uint64 ofs, void *buf, size_t n)
{
    zuar_zipw *w = (zuar_zipw *)opaque;
    size_t want, got;

    if (ofs != w->got) {
        w->src_error = 1;
        return 0;
    }
    if (w->left == 0) {
        if (fgetc(w->src) != EOF) {
            w->src_longer = 1;
        } else if (ferror(w->src)) {
            w->src_error = 1;
        }
        return 0;
    }
    want = (uint64_t)n < w->left ? n : (size_t)w->left;
    got = fread(buf, 1, want, w->src);
    if (got < want && ferror(w->src)) {
        w->src_error = 1;
    }
    w->left -= got;
    w->got += got;
    w->since += got;
    if (w->tick != NULL && w->since >= TICK_BYTES) {
        w->since = 0;
        w->tick(w->tick_ctx);
    }
    return got;
}

uint64_t zuar_zipw_bound(uint64_t size, int deflate)
{
    uint64_t extra;

    if (!deflate) {
        return size;
    }
    extra = (size >> 10) + 64;
    return size > UINT64_MAX - extra ? UINT64_MAX : size + extra;
}

static uint64_t add_sat(uint64_t a, uint64_t b)
{
    return a > UINT64_MAX - b ? UINT64_MAX : a + b;
}

int zuar_zipw_needs_zip64(size_t n, const uint64_t *sizes,
                          const size_t *name_lens, int deflate)
{
    uint64_t total = END_SIZE + MINIZ_SLACK;

    if ((uint64_t)n >= ZUAR_ZIP_MAX16) {
        return 1;
    }
    for (size_t i = 0; i < n; i++) {
        uint64_t name = name_lens != NULL ? (uint64_t)name_lens[i] : 0;
        if (sizes[i] >= ZUAR_ZIP_MAX32) {
            return 1;
        }
        total = add_sat(total, LOCAL_SIZE + ZIP64_EXTRA_MAX + name);
        total = add_sat(total, zuar_zipw_bound(sizes[i], deflate));
        total = add_sat(total, CENTRAL_SIZE + ZIP64_EXTRA_MAX + name);
    }
    return total >= ZUAR_ZIP_MAX32;
}

int zuar_zipw_entry_ok(int zip64, uint64_t u, uint64_t c, uint64_t o)
{
    if (!zip64) {
        return u < ZUAR_ZIP_MAX32 && c < ZUAR_ZIP_MAX32 &&
               o < ZUAR_ZIP_MAX32;
    }
    if (u >= ZUAR_ZIP_MAX32) {
        /* The extra field holds u, c and then o: a reader that skips c
         * because the header's field is not all ones reads c as o. */
        return c >= ZUAR_ZIP_MAX32 || o < ZUAR_ZIP_MAX32;
    }
    /* No sizes in the extra field: c must fit its own field. */
    return c < ZUAR_ZIP_MAX32;
}

zuar_status zuar_zipw_open(zuar_zipw **out, const char *path, int zip64,
                           zuar_tick tick, void *tick_ctx)
{
    zuar_zipw *w;

    if (out == NULL) {
        return ZUAR_E_ARG;
    }
    *out = NULL;
    if (path == NULL) {
        return ZUAR_E_ARG;
    }
    w = calloc(1, sizeof *w);
    if (w == NULL) {
        return ZUAR_E_NOMEM;
    }
    w->zip64 = zip64 != 0;
    w->tick = tick;
    w->tick_ctx = tick_ctx;
    errno = 0;
    w->out = zuar_fopen(path, "wb");
    if (w->out == NULL) {
        int nomem = errno == ENOMEM;
        free(w);
        return nomem ? ZUAR_E_NOMEM : ZUAR_E_WRITE;
    }
    mz_zip_zero_struct(&w->mz);
    w->mz.m_pWrite = w_write;
    w->mz.m_pIO_opaque = w;
    w->mz.m_pAlloc = w_alloc;
    w->mz.m_pFree = w_free;
    w->mz.m_pRealloc = w_realloc;
    w->mz.m_pAlloc_opaque = w;
    if (!mz_zip_writer_init_v2(&w->mz, 0,
                               w->zip64 ? MZ_ZIP_FLAG_WRITE_ZIP64 : 0)) {
        zuar_status st = w->nomem ? ZUAR_E_NOMEM : ZUAR_E_WRITE;
        zuar_zipw_close(w);
        return st;
    }
    w->mz_live = 1;
    *out = w;
    return ZUAR_OK;
}

/* The ZIP64 extra field miniz puts in a local header (with
 * MZ_ZIP_FLAG_WRITE_HEADER_SET_SIZE): the two sizes when the member is
 * 0xFFFFFFFF bytes or more, the offset when it is that far in. */
static uint64_t local_extra(int zip64, uint64_t size, uint64_t ofs)
{
    uint64_t n = 0;

    if (!zip64 || (size < ZUAR_ZIP_MAX32 && ofs < ZUAR_ZIP_MAX32)) {
        return 0;
    }
    if (size >= ZUAR_ZIP_MAX32) {
        n += 16;
    }
    if (ofs >= ZUAR_ZIP_MAX32) {
        n += 8;
    }
    return 4 + n;
}

zuar_status zuar_zipw_add(zuar_zipw *w, const char *name, size_t name_len,
                          const char *src, uint64_t size, double mtime,
                          int deflate)
{
    MZ_TIME_T t;
    uint64_t ofs, header, comp;
    mz_bool ok;
    mz_uint flags;
    zuar_status st = ZUAR_OK;

    if (w == NULL || !w->mz_live || name == NULL || src == NULL ||
        name_len == 0 || memchr(name, '\0', name_len) != NULL) {
        return ZUAR_E_ARG;
    }
    if (name_len > ZUAR_ZIP_NAME_MAX) {
        return ZUAR_E_UNWRITABLE;
    }
    /* The DOS fields end in 2107; a time_t of 32 bits ends in 2038. */
    if (!(mtime >= 0 && mtime <= 4354819199.0) ||
        (sizeof(MZ_TIME_T) < 8 && mtime > 2147483647.0)) {
        return ZUAR_E_UNWRITABLE;
    }
    t = (MZ_TIME_T)mtime;
    if ((double)t != mtime) {
        return ZUAR_E_UNWRITABLE;
    }
    free(w->name);
    w->name = malloc(name_len + 1);
    if (w->name == NULL) {
        return ZUAR_E_NOMEM;
    }
    memcpy(w->name, name, name_len);
    w->name[name_len] = '\0';

    /* Only a regular file: a FIFO would block the open, a device never
     * end (#50). */
    if (zuar_fs_regular(src) != 1) {
        return ZUAR_E_OPEN;
    }
    errno = 0;
    w->src = zuar_fopen(src, "rb");
    if (w->src == NULL) {
        return errno == ENOMEM ? ZUAR_E_NOMEM : ZUAR_E_OPEN;
    }
    w->left = size;
    w->got = 0;
    w->src_error = 0;
    w->src_longer = 0;
    w->nomem = 0;

    ofs = w->mz.m_archive_size;
    flags = (mz_uint)(deflate ? ZUAR_ZIPW_LEVEL : 0) |
            MZ_ZIP_FLAG_WRITE_HEADER_SET_SIZE;
    ok = mz_zip_writer_add_read_buf_callback(&w->mz, w->name, w_read, w,
                                             size, &t, NULL, 0, flags, NULL,
                                             0, NULL, 0);
    /* miniz asks no more of the callback than the size it was given, and
     * nothing at all of a member of size 0, so the probe in w_read() may
     * never have run: a file measured empty that has grown, or one
     * holding bytes past its measured size, is found here (#50). */
    if (ok && !w->src_error && !w->src_longer && w->got == size) {
        if (fgetc(w->src) != EOF) {
            w->src_longer = 1;
        } else if (ferror(w->src)) {
            w->src_error = 1;
        }
    }
    fclose(w->src);
    w->src = NULL;

    if (!ok) {
        mz_zip_error err = mz_zip_get_last_error(&w->mz);
        if (w->nomem || err == MZ_ZIP_ALLOC_FAILED) {
            st = ZUAR_E_NOMEM;
        } else if (w->src_error || err == MZ_ZIP_FILE_READ_FAILED) {
            st = ZUAR_E_READ;
        } else if (w->io_error || err == MZ_ZIP_FILE_WRITE_FAILED) {
            st = ZUAR_E_WRITE;
        } else if (err == MZ_ZIP_ARCHIVE_TOO_LARGE ||
                   err == MZ_ZIP_FILE_TOO_LARGE ||
                   err == MZ_ZIP_TOO_MANY_FILES ||
                   err == MZ_ZIP_UNSUPPORTED_CDIR_SIZE ||
                   err == MZ_ZIP_INVALID_FILENAME) {
            st = ZUAR_E_UNWRITABLE;
        } else {
            st = ZUAR_E_WRITE;
        }
        return st;
    }
    if (w->src_error) {
        return ZUAR_E_READ;
    }
    if (w->got != size || w->src_longer) {
        /* The file changed size since the caller measured it. */
        return ZUAR_E_READ;
    }
    if (w->io_error) {
        return ZUAR_E_WRITE;
    }
    header = LOCAL_SIZE + name_len + local_extra(w->zip64, size, ofs);
    if (w->mz.m_archive_size < ofs + header) {
        return ZUAR_E_WRITE;
    }
    comp = w->mz.m_archive_size - ofs - header;
    if (!zuar_zipw_entry_ok(w->zip64, size, comp, ofs)) {
        return ZUAR_E_UNWRITABLE;
    }
    return ZUAR_OK;
}

zuar_status zuar_zipw_finish(zuar_zipw *w)
{
    zuar_status st = ZUAR_OK;

    if (w == NULL || !w->mz_live) {
        return ZUAR_E_ARG;
    }
    if (!mz_zip_writer_finalize_archive(&w->mz)) {
        mz_zip_error err = mz_zip_get_last_error(&w->mz);
        if (w->nomem || err == MZ_ZIP_ALLOC_FAILED) {
            st = ZUAR_E_NOMEM;
        } else if (err == MZ_ZIP_TOO_MANY_FILES) {
            st = ZUAR_E_UNWRITABLE;
        } else {
            st = ZUAR_E_WRITE;
        }
    }
    if (st == ZUAR_OK && w->io_error) {
        st = ZUAR_E_WRITE;
    }
    mz_zip_writer_end(&w->mz);
    w->mz_live = 0;
    if (fclose(w->out) != 0 && st == ZUAR_OK) {
        st = ZUAR_E_WRITE;
    }
    w->out = NULL;
    return st;
}

void zuar_zipw_close(zuar_zipw *w)
{
    if (w == NULL) {
        return;
    }
    if (w->mz_live) {
        mz_zip_writer_end(&w->mz);
        w->mz_live = 0;
    }
    while (w->blocks != NULL) {
        block *b = w->blocks;
        w->blocks = b->link.next;
        free(b);
    }
    if (w->src != NULL) {
        fclose(w->src);
    }
    if (w->out != NULL) {
        fclose(w->out);
    }
    free(w->name);
    free(w);
}
