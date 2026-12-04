/* The C interface of inst/include/zuarchive.h (roadmap Stage 7, design
 * section 5): one zuar_archive over whichever of the three readers its
 * bytes need, the functions consumers call by name from libzuarchive.a,
 * and the table zuarchive_static_api() returns and ../zuarchive.c
 * registers with R_RegisterCCallable(). R-free like the rest of core/.
 *
 * An archive holds its reader open from zuar_archive_open_*() to
 * zuar_archive_close(): a C consumer opens once and reads many members,
 * where the R handle reopens its source at each use. The readers own every
 * buffer they stream through, so a member read twice, or a stream a sink
 * stopped, leaves the reader as it was (the fuzz harnesses read each
 * member three times on one reader).
 */
#include <stdlib.h>
#include <string.h>

#include "zuar_cfb.h"
#include "zuar_core.h"
#include "zuar_tar.h"
#include "zuar_zip.h"

struct zuar_archive {
    zuar_format format;
    zuar_zip *zip; /* exactly one of the three is set */
    zuar_cfb *cfb;
    zuar_tar *tar;
    zuar_member *members; /* the members open on it, a list */
    /* 1 while a stream runs (zuar_archive_stream(), and _read() through
     * it): a sink that calls back in is refused with ZUAR_E_BUSY, since
     * the reader's buffers are the running stream's (#48). close_pending
     * is a close called meanwhile, done once the stream returns. */
    int busy;
    int close_pending;
};

/* A member being pulled (zuar_archive_member_open()). A ZIP member keeps
 * the decoder's state (zuar_zip_member); a tar member is a position in
 * its data, read where it lies; a Compound File stream is read whole at
 * open, its chain checked first, and handed out from that copy. a is NULL
 * once the archive has been closed under it. */
struct zuar_member {
    zuar_archive *a;
    zuar_member *prev, *next;
    zuar_zip_member *zip;
    size_t index;
    uint64_t pos, size;   /* tar and Compound File: bytes handed, all */
    unsigned char *whole; /* Compound File: the stream */
    zuar_status err;      /* a failure, returned again */
};

/* The defaults of archive_limits() in R/limits.R; test-capi.R holds the
 * two equal. */
#define DEFAULT_MAX_ENTRIES 1e6
#define DEFAULT_MAX_MEMBER 1073741824.0 /* 2^30 */
#define DEFAULT_MAX_TOTAL 4294967296.0  /* 2^32 */
#define DEFAULT_MAX_RATIO 1000.0
#define DEFAULT_MAX_NAME 4096.0

uint32_t zuar_archive_abi_version(void)
{
    return (uint32_t)ZUARCHIVE_ABI_VERSION;
}

zuar_status zuar_archive_limits_default(zuar_archive_limits *out)
{
    if (out == NULL || out->struct_size < sizeof(zuar_archive_limits)) {
        return ZUAR_E_ARG;
    }
    out->max_entries = DEFAULT_MAX_ENTRIES;
    out->max_member = DEFAULT_MAX_MEMBER;
    out->max_total = DEFAULT_MAX_TOTAL;
    out->max_ratio = DEFAULT_MAX_RATIO;
    out->max_name = DEFAULT_MAX_NAME;
    return ZUAR_OK;
}

/* The core's limits from the caller's, checked by zuar_limits_set(). */
static zuar_status limits_from(zuar_limits *out,
                               const zuar_archive_limits *in)
{
    zuar_archive_limits def;
    double v[ZUAR_N_LIMITS];

    if (in == NULL) {
        def.struct_size = (uint32_t)sizeof def;
        zuar_archive_limits_default(&def);
        in = &def;
    } else if (in->struct_size < sizeof(zuar_archive_limits)) {
        return ZUAR_E_ARG;
    }
    v[0] = in->max_entries;
    v[1] = in->max_member;
    v[2] = in->max_total;
    v[3] = in->max_ratio;
    v[4] = in->max_name;
    return zuar_limits_set(out, v, ZUAR_N_LIMITS);
}

static int known_format(zuar_format f)
{
    return f == ZUAR_FORMAT_NONE || f == ZUAR_FORMAT_ZIP ||
           f == ZUAR_FORMAT_TAR || f == ZUAR_FORMAT_CFB;
}

/* Both opens: detect, settle the format as archive_open() does in
 * R/archive.R, and open the reader. */
static zuar_status archive_open(zuar_archive **out, const unsigned char *mem,
                                size_t len, const char *path,
                                zuar_format format,
                                const zuar_archive_limits *limits)
{
    zuar_limits lim;
    zuar_format sniffed = ZUAR_FORMAT_NONE;
    zuar_archive *a;
    zuar_status st;

    if (out == NULL) {
        return ZUAR_E_ARG;
    }
    *out = NULL;
    if (!known_format(format)) {
        return ZUAR_E_ARG;
    }
    st = limits_from(&lim, limits);
    if (st != ZUAR_OK) {
        return st;
    }
    st = zuar_detect_input(mem, len, path, &sniffed);
    if (st != ZUAR_OK) {
        return st;
    }
    if (format == ZUAR_FORMAT_NONE) {
        if (sniffed == ZUAR_FORMAT_NONE) {
            return ZUAR_E_UNSUPPORTED;
        }
        format = sniffed;
    } else if (sniffed != ZUAR_FORMAT_NONE && sniffed != format) {
        return ZUAR_E_ARG;
    }

    a = calloc(1, sizeof *a);
    if (a == NULL) {
        return ZUAR_E_NOMEM;
    }
    a->format = format;
    if (format == ZUAR_FORMAT_ZIP) {
        st = zuar_zip_open(&a->zip, mem, len, path, &lim);
    } else if (format == ZUAR_FORMAT_CFB) {
        st = zuar_cfb_open(&a->cfb, mem, len, path, &lim);
    } else {
        st = zuar_tar_open(&a->tar, mem, len, path, &lim);
    }
    if (st != ZUAR_OK) {
        zuar_archive_close(&a);
        return st;
    }
    *out = a;
    return ZUAR_OK;
}

zuar_status zuar_archive_open_mem(zuar_archive **out,
                                  const unsigned char *mem, size_t len,
                                  zuar_format format,
                                  const zuar_archive_limits *limits)
{
    if (mem == NULL && len > 0) {
        if (out != NULL) {
            *out = NULL;
        }
        return ZUAR_E_ARG;
    }
    return archive_open(out, mem, len, NULL, format, limits);
}

zuar_status zuar_archive_open_path(zuar_archive **out, const char *path,
                                   zuar_format format,
                                   const zuar_archive_limits *limits)
{
    /* The path is UTF-8 on every system (zuarchive.h); one that is not is
     * refused before anything is opened, here rather than only where
     * Windows would fail to convert it, so the contract is the same
     * everywhere (design section 5, 2026-12-03). */
    if (path == NULL ||
        !zuar_utf8_valid((const unsigned char *)path, strlen(path))) {
        if (out != NULL) {
            *out = NULL;
        }
        return ZUAR_E_ARG;
    }
    return archive_open(out, NULL, 0, path, format, limits);
}

/* What a member holds of its archive's reader, freed while the reader
 * is still there. */
static void member_detach(zuar_member *m)
{
    zuar_zip_member_free(m->zip);
    m->zip = NULL;
    free(m->whole);
    m->whole = NULL;
    if (m->a != NULL) {
        if (m->prev != NULL) {
            m->prev->next = m->next;
        } else {
            m->a->members = m->next;
        }
        if (m->next != NULL) {
            m->next->prev = m->prev;
        }
    }
    m->a = NULL;
    m->prev = m->next = NULL;
}

void zuar_archive_close(zuar_archive **a)
{
    if (a == NULL || *a == NULL) {
        return;
    }
    /* From a sink: the running stream still uses the reader, so the
     * archive is freed when it returns (zuar_archive_stream()). */
    if ((*a)->busy) {
        (*a)->close_pending = 1;
        *a = NULL;
        return;
    }
    /* Members still open lose their archive: every later read of them is
     * ZUAR_E_CLOSED, and zuar_member_close() frees what is left. */
    while ((*a)->members != NULL) {
        member_detach((*a)->members);
    }
    zuar_zip_close((*a)->zip);
    zuar_cfb_close((*a)->cfb);
    zuar_tar_close((*a)->tar);
    free(*a);
    *a = NULL;
}

zuar_format zuar_archive_format(const zuar_archive *a)
{
    return a == NULL ? ZUAR_FORMAT_NONE : a->format;
}

static size_t archive_count(const zuar_archive *a)
{
    return a->zip != NULL   ? zuar_zip_count(a->zip)
           : a->cfb != NULL ? zuar_cfb_count(a->cfb)
                            : zuar_tar_count(a->tar);
}

zuar_status zuar_archive_count(const zuar_archive *a, size_t *n)
{
    if (a == NULL) {
        return ZUAR_E_CLOSED;
    }
    if (n == NULL) {
        return ZUAR_E_ARG;
    }
    *n = archive_count(a);
    return ZUAR_OK;
}

zuar_status zuar_archive_entry_at(const zuar_archive *a, size_t index,
                                  zuar_archive_entry *out)
{
    if (a == NULL) {
        return ZUAR_E_CLOSED;
    }
    if (out == NULL || out->struct_size < sizeof(zuar_archive_entry) ||
        index >= archive_count(a)) {
        return ZUAR_E_ARG;
    }
    if (a->zip != NULL) {
        const zuar_zip_entry *e = zuar_zip_entry_at(a->zip, index);
        out->name = e->name;
        out->name_len = e->name_len;
        out->size = e->size;
        out->compressed = e->compressed;
        out->type = e->type;
        out->encrypted = e->encrypted != 0;
        out->has_mtime = 1;
        out->mtime = e->mtime;
    } else if (a->cfb != NULL) {
        const zuar_cfb_entry *e = zuar_cfb_entry_at(a->cfb, index);
        out->name = e->name;
        out->name_len = e->name_len;
        out->size = e->size;
        out->compressed = e->size;
        out->type = e->type;
        out->encrypted = 0;
        out->has_mtime = e->has_mtime != 0;
        out->mtime = e->has_mtime ? e->mtime : 0;
    } else {
        const zuar_tar_entry *e = zuar_tar_entry_at(a->tar, index);
        out->name = e->name;
        out->name_len = e->name_len;
        out->size = e->size;
        out->compressed = e->stored;
        out->type = e->type;
        out->encrypted = 0;
        out->has_mtime = 1;
        out->mtime = e->mtime;
    }
    return ZUAR_OK;
}

zuar_status zuar_archive_find(const zuar_archive *a, const char *name,
                              size_t len, size_t *index)
{
    if (a == NULL) {
        return ZUAR_E_CLOSED;
    }
    if (name == NULL || len == 0 || index == NULL) {
        return ZUAR_E_ARG;
    }
    return a->zip != NULL   ? zuar_zip_find(a->zip, name, len, index)
           : a->cfb != NULL ? zuar_cfb_find(a->cfb, name, len, index)
                            : zuar_tar_find(a->tar, name, len, index);
}

/* The member's checks (the readers' own, as archive_read() runs them). */
static zuar_status member_check(const zuar_archive *a, size_t index)
{
    return a->zip != NULL   ? zuar_zip_check(a->zip, index)
           : a->cfb != NULL ? zuar_cfb_check(a->cfb, index)
                            : zuar_tar_check(a->tar, index);
}

zuar_status zuar_archive_stream(zuar_archive *a, size_t index, size_t chunk,
                                zuar_sink sink, void *ctx,
                                uint64_t *delivered)
{
    uint64_t got = 0;
    zuar_status st;

    if (delivered != NULL) {
        *delivered = 0;
    }
    if (a == NULL) {
        return ZUAR_E_CLOSED;
    }
    if (a->busy) {
        return ZUAR_E_BUSY;
    }
    if (sink == NULL || index >= archive_count(a)) {
        return ZUAR_E_ARG;
    }
    /* Each reader's stream runs the member's checks itself. */
    a->busy = 1;
    st = a->zip != NULL
             ? zuar_zip_stream(a->zip, index, chunk, sink, ctx, &got)
         : a->cfb != NULL
             ? zuar_cfb_stream(a->cfb, index, chunk, sink, ctx, &got)
             : zuar_tar_stream(a->tar, index, chunk, sink, ctx, &got);
    a->busy = 0;
    if (delivered != NULL) {
        *delivered = got;
    }
    if (a->close_pending) {
        /* Closed from the sink: now nothing uses it. */
        a->close_pending = 0;
        zuar_archive_close(&a);
    }
    return st;
}

/* The bytes a read hands over: the declared size, or none for a tar
 * directory or link, whose size field carries no data (as R's
 * member_size() in ../zuarchive.c). */
static uint64_t member_size(const zuar_archive *a, size_t index)
{
    if (a->tar != NULL) {
        const zuar_tar_entry *e = zuar_tar_entry_at(a->tar, index);
        return e->type == ZUAR_TYPE_FILE ? e->size : 0;
    }
    return a->cfb != NULL ? zuar_cfb_entry_at(a->cfb, index)->size
                          : zuar_zip_entry_at(a->zip, index)->size;
}

typedef struct {
    unsigned char *buf;
    size_t cap;
    size_t len;
} fill;

/* Copies into the buffer sized from the declared size; a reader never
 * hands over more than that, and one that did would stop here. */
static int fill_sink(void *ctx, const unsigned char *buf, size_t n)
{
    fill *f = (fill *)ctx;
    if (n > f->cap - f->len) {
        return 1;
    }
    memcpy(f->buf + f->len, buf, n);
    f->len += n;
    return 0;
}

zuar_status zuar_archive_read(zuar_archive *a, size_t index,
                              unsigned char **out, size_t *len)
{
    fill f;
    uint64_t size;
    zuar_status st;

    if (a == NULL) {
        return ZUAR_E_CLOSED;
    }
    if (a->busy) {
        return ZUAR_E_BUSY;
    }
    if (out == NULL || len == NULL || index >= archive_count(a)) {
        return ZUAR_E_ARG;
    }
    /* The checks first, so a member over max_member is refused before its
     * declared size is allocated; the reader's stream runs them again. */
    st = member_check(a, index);
    if (st != ZUAR_OK) {
        return st;
    }
    size = member_size(a, index);
    if (size >= (uint64_t)SIZE_MAX) {
        return ZUAR_E_NOMEM;
    }
    f.cap = (size_t)size;
    f.len = 0;
    /* One byte more than the member, so an empty member is a pointer to
     * free like any other. */
    f.buf = malloc(f.cap + 1);
    if (f.buf == NULL) {
        return ZUAR_E_NOMEM;
    }
    /* Streamed even when empty: an empty ZIP member's CRC and method are
     * still checked, as archive_read() checks them. */
    st = zuar_archive_stream(a, index, 0, fill_sink, &f, NULL);
    if (st == ZUAR_E_SINK || (st == ZUAR_OK && f.len != f.cap)) {
        st = ZUAR_E_MALFORMED;
    }
    if (st != ZUAR_OK) {
        free(f.buf);
        return st;
    }
    *out = f.buf;
    *len = f.len;
    return ZUAR_OK;
}

zuar_status zuar_archive_cfb_stream(zuar_archive *a, const char *name,
                                    size_t len, unsigned char **out,
                                    size_t *out_len)
{
    const zuar_cfb_entry *first;
    const char *slash;
    size_t root, index;
    char *path;
    zuar_status st;

    if (a == NULL) {
        return ZUAR_E_CLOSED;
    }
    if (a->busy) {
        return ZUAR_E_BUSY;
    }
    if (a->cfb == NULL || name == NULL || len == 0 || out == NULL ||
        out_len == NULL) {
        return ZUAR_E_ARG;
    }
    /* Every path starts with the root entry's name and a "/"; the first
     * entry's path says what that name is. No entry, no stream. */
    first = zuar_cfb_entry_at(a->cfb, 0);
    if (first == NULL) {
        return ZUAR_E_NO_MEMBER;
    }
    slash = memchr(first->name, '/', first->name_len);
    if (slash == NULL) {
        return ZUAR_E_MALFORMED;
    }
    root = (size_t)(slash - first->name) + 1;
    if (len > SIZE_MAX - root) {
        return ZUAR_E_ARG;
    }
    path = malloc(root + len);
    if (path == NULL) {
        return ZUAR_E_NOMEM;
    }
    memcpy(path, first->name, root);
    memcpy(path + root, name, len);
    st = zuar_cfb_find(a->cfb, path, root + len, &index);
    free(path);
    if (st != ZUAR_OK) {
        return st;
    }
    return zuar_archive_read(a, index, out, out_len);
}

/* ---- members: the pull reader ------------------------------------------ */

zuar_status zuar_archive_member_open(zuar_archive *a, size_t index,
                                     zuar_member **out)
{
    zuar_member *m;
    zuar_status st;

    if (out != NULL) {
        *out = NULL;
    }
    if (a == NULL) {
        return ZUAR_E_CLOSED;
    }
    if (a->busy) {
        return ZUAR_E_BUSY;
    }
    if (out == NULL || index >= archive_count(a)) {
        return ZUAR_E_ARG;
    }
    st = member_check(a, index);
    if (st != ZUAR_OK) {
        return st;
    }
    m = calloc(1, sizeof *m);
    if (m == NULL) {
        return ZUAR_E_NOMEM;
    }
    m->index = index;
    if (a->zip != NULL) {
        st = zuar_zip_member_open(a->zip, index, &m->zip);
    } else if (a->cfb != NULL) {
        size_t len = 0;
        st = zuar_archive_read(a, index, &m->whole, &len);
        m->size = len;
    } else {
        m->size = member_size(a, index);
    }
    if (st != ZUAR_OK) {
        free(m);
        return st;
    }
    m->a = a;
    m->next = a->members;
    if (a->members != NULL) {
        a->members->prev = m;
    }
    a->members = m;
    *out = m;
    return ZUAR_OK;
}

zuar_status zuar_member_read(zuar_member *m, unsigned char *buf, size_t cap,
                             size_t *got)
{
    size_t n;
    zuar_status st = ZUAR_OK;

    if (got != NULL) {
        *got = 0;
    }
    if (m == NULL || m->a == NULL) {
        return ZUAR_E_CLOSED;
    }
    if (buf == NULL || cap == 0 || got == NULL) {
        return ZUAR_E_ARG;
    }
    if (m->err != ZUAR_OK) {
        return m->err;
    }
    /* Not sticky: the member reads once the stream has returned. */
    if (m->a->busy) {
        return ZUAR_E_BUSY;
    }
    if (m->zip != NULL) {
        st = zuar_zip_member_read(m->zip, buf, cap, got);
    } else {
        n = m->size - m->pos < (uint64_t)cap ? (size_t)(m->size - m->pos)
                                             : cap;
        if (n > 0) {
            if (m->whole != NULL) {
                memcpy(buf, m->whole + m->pos, n);
            } else {
                st = zuar_tar_member_data(m->a->tar, m->index, m->pos, buf,
                                          n);
            }
        }
        if (st == ZUAR_OK) {
            m->pos += n;
            *got = n;
        }
    }
    if (st != ZUAR_OK) {
        m->err = st;
    }
    return st;
}

void zuar_member_close(zuar_member **m)
{
    if (m == NULL || *m == NULL) {
        return;
    }
    member_detach(*m);
    free(*m);
    *m = NULL;
}

void zuar_archive_free_bytes(void *p)
{
    free(p);
}

const char *zuar_status_string(zuar_status status)
{
    switch (status) {
    case ZUAR_OK: return "success";
    case ZUAR_E_ARG: return "a NULL pointer or an out-of-range argument";
    case ZUAR_E_OPEN: return "the path could not be opened";
    case ZUAR_E_READ: return "the path could not be read";
    case ZUAR_E_NOMEM: return "out of memory";
    case ZUAR_E_CHANGED: return "the source no longer has the format it had";
    case ZUAR_E_CLOSED: return "the archive is closed";
    case ZUAR_E_MALFORMED: return "the archive is malformed";
    case ZUAR_E_ENCRYPTED: return "the member is encrypted";
    case ZUAR_E_UNSUPPORTED: return "a format, method or feature not read";
    case ZUAR_E_CRC: return "the member's checksum does not match";
    case ZUAR_E_NO_MEMBER: return "no member has that name";
    case ZUAR_E_DUPLICATE: return "more than one member has that name";
    case ZUAR_E_NAME: return "a member name the format forbids";
    case ZUAR_E_LIMIT_ENTRIES: return "max_entries exceeded";
    case ZUAR_E_LIMIT_MEMBER: return "max_member exceeded";
    case ZUAR_E_LIMIT_TOTAL: return "max_total exceeded";
    case ZUAR_E_LIMIT_RATIO: return "max_ratio exceeded";
    case ZUAR_E_LIMIT_NAME: return "max_name exceeded";
    case ZUAR_E_SINK: return "the sink asked to stop";
    case ZUAR_E_WRITE: return "an output file could not be written";
    case ZUAR_E_PATH: return "a member path that is not safe to write";
    case ZUAR_E_EXISTS: return "the extraction target exists already";
    case ZUAR_E_UNWRITABLE: return "a member the ZIP writer cannot represent";
    case ZUAR_E_COMPRESSED: return "a compression around the tar not read";
    case ZUAR_E_PRIVILEGE: return "a symbolic link the process may not create";
    case ZUAR_E_BUSY: return "the archive is in a call that has not returned";
    }
    return "unknown status";
}

/* Static and const: one table for the life of the process, which a
 * consumer may cache, and no writable state in the archive. */
static const zuarchive_api_v1 api_v1 = {
    (uint32_t)ZUARCHIVE_ABI_VERSION,
    (uint32_t)sizeof(zuarchive_api_v1),
    zuar_archive_abi_version,
    zuar_archive_limits_default,
    zuar_archive_open_mem,
    zuar_archive_open_path,
    zuar_archive_close,
    zuar_archive_format,
    zuar_archive_count,
    zuar_archive_entry_at,
    zuar_archive_find,
    zuar_archive_read,
    zuar_archive_stream,
    zuar_archive_cfb_stream,
    zuar_archive_free_bytes,
    zuar_status_string,
    zuar_archive_member_open,
    zuar_member_read,
    zuar_member_close};

const zuarchive_api_v1 *zuarchive_static_api(void)
{
    return &api_v1;
}

const zuarchive_api_v1 *zuarchive_get_api(uint32_t requested)
{
    return requested == (uint32_t)ZUARCHIVE_ABI_VERSION ? &api_v1 : NULL;
}
