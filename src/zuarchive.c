/* The R glue: .Call entry points over the core in core/. Errors are not
 * raised here. Each entry point returns a status code and R/conditions.R
 * turns it into a classed condition, so no R error can unwind past memory
 * or a FILE* the C side holds (the unwind guard in .agents/assurance.md).
 *
 * The handle (design section 4) is an external pointer:
 *   address    a zuar_handle, owned by the pointer and freed by its
 *              finalizer (onexit = TRUE), or NULL once released or after
 *              serialize()/unserialize(), which R restores with a NULL
 *              address;
 *   tag        the symbol zuarchive_handle, checked before any use;
 *   protected  the raw vector of a memory handle, which keeps it alive;
 *              R counts this reference, so assigning into the caller's
 *              copy duplicates it rather than changing the bytes under the
 *              handle (test-handle.R); or R_NilValue for a path handle,
 *              which reopens its path at each use and keeps no descriptor
 *              between calls.
 */
#define R_NO_REMAP
#include <stdint.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include <R.h>
#include <Rinternals.h>
#include <R_ext/Rdynload.h>
#include <R_ext/Visibility.h>

#include "core/zuar_cfb.h"
#include "core/zuar_core.h"
#include "core/zuar_path.h"
#include "core/zuar_tar.h"
#include "core/zuar_tarw.h"
#include "core/zuar_zip.h"
#include "core/zuar_zipw.h"

/* zuarchive_api(), as a consumer with Imports: zuarchive resolves the table;
 * the test probes below go through it. */
#include "../inst/include/zuarchive-r.h"

/* A path string for the core, under core/zuar_fs.h's rule: UTF-8 on
 * Windows, where the core opens it through the wide functions, so a name
 * outside the code page opens (R 4.1's native encoding there is the code
 * page); the native encoding elsewhere, the bytes R's own file functions
 * hand the file system (design section 5, 2026-12-03). It may allocate on
 * R's heap: call it before anything outside R's heap is held. */
static const char *core_path(SEXP s)
{
#if defined(_WIN32)
    return Rf_translateCharUTF8(s);
#else
    return Rf_translateChar(s);
#endif
}

/* The same path back as an R string, marked as what core_path() made. */
static SEXP core_path_sexp(const char *path)
{
#if defined(_WIN32)
    return Rf_ScalarString(Rf_mkCharCE(path, CE_UTF8));
#else
    return Rf_mkString(path);
#endif
}

static SEXP handle_tag(void)
{
    return Rf_install("zuarchive_handle");
}

/* The handle behind x, or NULL when x is not a live zuarchive handle. */
static zuar_handle *handle_get(SEXP x)
{
    if (TYPEOF(x) != EXTPTRSXP || R_ExternalPtrTag(x) != handle_tag()) {
        return NULL;
    }
    return (zuar_handle *)R_ExternalPtrAddr(x);
}

/* Idempotent: the address is cleared before the memory is freed, so a
 * second call, from gc() after an early release, finds NULL and returns. */
static void handle_finalize(SEXP x)
{
    zuar_handle *h;

    if (TYPEOF(x) != EXTPTRSXP) {
        return;
    }
    h = (zuar_handle *)R_ExternalPtrAddr(x);
    if (h == NULL) {
        return;
    }
    R_ClearExternalPtr(x);
    R_SetExternalPtrProtected(x, R_NilValue);
    zuar_handle_free(h);
}

static SEXP status_format(int status, int format)
{
    SEXP out = PROTECT(Rf_allocVector(INTSXP, 2));
    INTEGER(out)[0] = status;
    INTEGER(out)[1] = format;
    UNPROTECT(1);
    return out;
}

/* c(status, format) for a raw vector, or for a path given as one string in
 * the native encoding. */
SEXP zuarchive_detect(SEXP x)
{
    zuar_format f = ZUAR_FORMAT_NONE;
    zuar_status st;

    /* zuar_detect_input() allocates nothing of R's and frees what it
     * allocates before it returns, so no R error can strike while it holds
     * memory or a file. */
    if (TYPEOF(x) == RAWSXP) {
        st = zuar_detect_input(RAW(x), (size_t)XLENGTH(x), NULL, &f);
        return status_format(st, f);
    }
    if (TYPEOF(x) == STRSXP && XLENGTH(x) == 1 &&
        STRING_ELT(x, 0) != NA_STRING) {
        const char *path = core_path(STRING_ELT(x, 0));
        st = zuar_detect_input(NULL, 0, path, &f);
        return status_format(st, f);
    }
    return status_format(ZUAR_E_ARG, ZUAR_FORMAT_NONE);
}

/* A new handle over src: a raw vector, or one path string. R has detected
 * the bytes (sniffed) and settled the format; limits is the double vector
 * archive_limits() validated. Returns the handle, or an integer status. */
SEXP zuarchive_open(SEXP src, SEXP format, SEXP sniffed, SEXP limits)
{
    zuar_limits lim;
    zuar_handle *h;
    const char *path = NULL;
    zuar_source source;
    SEXP ptr;
    SEXP cls;

    if (TYPEOF(limits) != REALSXP ||
        zuar_limits_set(&lim, REAL(limits), (size_t)XLENGTH(limits)) !=
            ZUAR_OK ||
        TYPEOF(format) != INTSXP || XLENGTH(format) != 1 ||
        TYPEOF(sniffed) != INTSXP || XLENGTH(sniffed) != 1) {
        return Rf_ScalarInteger(ZUAR_E_ARG);
    }
    if (TYPEOF(src) == RAWSXP) {
        source = ZUAR_SRC_MEM;
    } else if (TYPEOF(src) == STRSXP && XLENGTH(src) == 1 &&
               STRING_ELT(src, 0) != NA_STRING) {
        source = ZUAR_SRC_PATH;
        /* Translated before anything is allocated outside R's heap: it may
         * allocate, and an error there must not leak the handle. */
        path = core_path(STRING_ELT(src, 0));
    } else {
        return Rf_ScalarInteger(ZUAR_E_ARG);
    }

    /* The pointer and its finalizer exist before the handle does, so an
     * allocation error in R between here and R_SetExternalPtrAddr leaks
     * nothing: the finalizer of a NULL address is a no-op. */
    ptr = PROTECT(R_MakeExternalPtr(NULL, handle_tag(),
                                    source == ZUAR_SRC_MEM ? src
                                                           : R_NilValue));
    R_RegisterCFinalizerEx(ptr, handle_finalize, TRUE);
    cls = PROTECT(Rf_mkString("zuarchive_handle"));
    Rf_setAttrib(ptr, R_ClassSymbol, cls);

    h = zuar_handle_new(source, path, (zuar_format)INTEGER(format)[0],
                        (zuar_format)INTEGER(sniffed)[0], &lim);
    if (h == NULL) {
        UNPROTECT(2);
        return Rf_ScalarInteger(ZUAR_E_NOMEM);
    }
    R_SetExternalPtrAddr(ptr, h);
    UNPROTECT(2);
    return ptr;
}

/* c(status, format): whether the handle is live and its bytes still detect
 * as they did at open, and the format it reads them as. */
SEXP zuarchive_handle_check(SEXP x)
{
    zuar_handle *h = handle_get(x);
    zuar_status st;

    if (h == NULL) {
        return status_format(ZUAR_E_CLOSED, ZUAR_FORMAT_NONE);
    }
    if (h->source == ZUAR_SRC_MEM) {
        SEXP raw = R_ExternalPtrProtected(x);
        if (TYPEOF(raw) != RAWSXP) {
            return status_format(ZUAR_E_CLOSED, ZUAR_FORMAT_NONE);
        }
        st = zuar_handle_check(h, RAW(raw), (size_t)XLENGTH(raw));
    } else {
        st = zuar_handle_check(h, NULL, 0);
    }
    return status_format(st, h->format);
}

/* What the handle holds, as C sees it: list(source, format, path, size,
 * limits), or NULL when it is not live. The limits are the C struct's
 * fields, so a test can assert what arrived rather than what was sent. */
SEXP zuarchive_handle_info(SEXP x)
{
    zuar_handle *h = handle_get(x);
    SEXP out, names, lim;

    if (h == NULL) {
        return R_NilValue;
    }
    out = PROTECT(Rf_allocVector(VECSXP, 5));
    names = PROTECT(Rf_allocVector(STRSXP, 5));
    SET_STRING_ELT(names, 0, Rf_mkChar("source"));
    SET_STRING_ELT(names, 1, Rf_mkChar("format"));
    SET_STRING_ELT(names, 2, Rf_mkChar("path"));
    SET_STRING_ELT(names, 3, Rf_mkChar("size"));
    SET_STRING_ELT(names, 4, Rf_mkChar("limits"));
    Rf_setAttrib(out, R_NamesSymbol, names);

    SET_VECTOR_ELT(out, 0,
                   Rf_mkString(h->source == ZUAR_SRC_MEM ? "raw" : "path"));
    SET_VECTOR_ELT(out, 1, Rf_ScalarInteger(h->format));
    if (h->source == ZUAR_SRC_PATH) {
        SET_VECTOR_ELT(out, 2, core_path_sexp(h->path));
        SET_VECTOR_ELT(out, 3, Rf_ScalarReal(NA_REAL));
    } else {
        SEXP raw = R_ExternalPtrProtected(x);
        SET_VECTOR_ELT(out, 2, Rf_ScalarString(NA_STRING));
        SET_VECTOR_ELT(out, 3, Rf_ScalarReal(
            TYPEOF(raw) == RAWSXP ? (double)XLENGTH(raw) : NA_REAL));
    }
    lim = PROTECT(Rf_allocVector(REALSXP, ZUAR_N_LIMITS));
    REAL(lim)[0] = h->limits.max_entries;
    REAL(lim)[1] = h->limits.max_member;
    REAL(lim)[2] = h->limits.max_total;
    REAL(lim)[3] = h->limits.max_ratio;
    REAL(lim)[4] = h->limits.max_name;
    SET_VECTOR_ELT(out, 4, lim);
    UNPROTECT(3);
    return out;
}

/* Runs the finalizer now. TRUE when it freed a live handle, FALSE when
 * there was nothing to free: the second of two calls, or a handle restored
 * by unserialize(). */
SEXP zuarchive_handle_release(SEXP x)
{
    int live = handle_get(x) != NULL;
    if (live) {
        handle_finalize(x);
    }
    return Rf_ScalarLogical(live);
}

/* The core's enum values by name, so R never hardcodes a number that a
 * renumbering in zuar_core.h would silently remap. */
SEXP zuarchive_codes(void)
{
    static const char *names[] = {
        "ZUAR_OK",          "ZUAR_E_ARG",       "ZUAR_E_OPEN",
        "ZUAR_E_READ",      "ZUAR_E_NOMEM",     "ZUAR_E_CHANGED",
        "ZUAR_E_CLOSED",    "ZUAR_E_MALFORMED", "ZUAR_E_ENCRYPTED",
        "ZUAR_E_UNSUPPORTED", "ZUAR_E_CRC",     "ZUAR_E_NO_MEMBER",
        "ZUAR_E_DUPLICATE", "ZUAR_E_NAME",      "ZUAR_E_LIMIT_ENTRIES",
        "ZUAR_E_LIMIT_MEMBER", "ZUAR_E_LIMIT_TOTAL", "ZUAR_E_LIMIT_RATIO",
        "ZUAR_E_LIMIT_NAME", "ZUAR_E_SINK",     "ZUAR_E_WRITE",
        "ZUAR_E_PATH",      "ZUAR_E_EXISTS",    "ZUAR_E_UNWRITABLE",
        "ZUAR_FORMAT_NONE",
        "ZUAR_FORMAT_ZIP",  "ZUAR_FORMAT_TAR",  "ZUAR_FORMAT_CFB",
        "ZUAR_SNIFF_LEN",   "ZUAR_TYPE_FILE",   "ZUAR_TYPE_DIR",
        "ZUAR_TYPE_SYMLINK", "ZUAR_ZIP_NAME_MAX", "ZUAR_PATH_OK",
        "ZUAR_PATH_EMPTY",  "ZUAR_PATH_NUL",    "ZUAR_PATH_BACKSLASH",
        "ZUAR_PATH_ABSOLUTE", "ZUAR_PATH_COLON", "ZUAR_PATH_DOTDOT",
        "ZUAR_PATH_RESERVED", "ZUAR_PATH_TRAILING", "ZUAR_PATH_OUTSIDE",
        "ZUAR_E_COMPRESSED", "ZUAR_E_PRIVILEGE", "ZUAR_TYPE_HARDLINK",
        "ZUAR_TYPE_OTHER",  "ZUAR_TAR_NAME_MAX", "ZUAR_TAR_BLOCK",
        "ZUAR_E_BUSY"};
    static const int values[] = {
        ZUAR_OK,          ZUAR_E_ARG,       ZUAR_E_OPEN,
        ZUAR_E_READ,      ZUAR_E_NOMEM,     ZUAR_E_CHANGED,
        ZUAR_E_CLOSED,    ZUAR_E_MALFORMED, ZUAR_E_ENCRYPTED,
        ZUAR_E_UNSUPPORTED, ZUAR_E_CRC,     ZUAR_E_NO_MEMBER,
        ZUAR_E_DUPLICATE, ZUAR_E_NAME,      ZUAR_E_LIMIT_ENTRIES,
        ZUAR_E_LIMIT_MEMBER, ZUAR_E_LIMIT_TOTAL, ZUAR_E_LIMIT_RATIO,
        ZUAR_E_LIMIT_NAME, ZUAR_E_SINK,     ZUAR_E_WRITE,
        ZUAR_E_PATH,      ZUAR_E_EXISTS,    ZUAR_E_UNWRITABLE,
        ZUAR_FORMAT_NONE,
        ZUAR_FORMAT_ZIP,  ZUAR_FORMAT_TAR,  ZUAR_FORMAT_CFB,
        ZUAR_SNIFF_LEN,   ZUAR_TYPE_FILE,   ZUAR_TYPE_DIR,
        ZUAR_TYPE_SYMLINK, (int)ZUAR_ZIP_NAME_MAX, ZUAR_PATH_OK,
        ZUAR_PATH_EMPTY,  ZUAR_PATH_NUL,    ZUAR_PATH_BACKSLASH,
        ZUAR_PATH_ABSOLUTE, ZUAR_PATH_COLON, ZUAR_PATH_DOTDOT,
        ZUAR_PATH_RESERVED, ZUAR_PATH_TRAILING, ZUAR_PATH_OUTSIDE,
        ZUAR_E_COMPRESSED, ZUAR_E_PRIVILEGE, ZUAR_TYPE_HARDLINK,
        ZUAR_TYPE_OTHER,  (int)ZUAR_TAR_NAME_MAX, (int)ZUAR_TAR_BLOCK,
        ZUAR_E_BUSY};
    const int n = (int)(sizeof values / sizeof values[0]);
    SEXP out = PROTECT(Rf_allocVector(INTSXP, n));
    SEXP nm = PROTECT(Rf_allocVector(STRSXP, n));
    for (int i = 0; i < n; i++) {
        INTEGER(out)[i] = values[i];
        SET_STRING_ELT(nm, i, Rf_mkChar(names[i]));
    }
    Rf_setAttrib(out, R_NamesSymbol, nm);
    UNPROTECT(2);
    return out;
}

/* c(linked, header): mz_version() from the miniz linked out of
 * libzukomp.a, and MZ_VERSION from the miniz.h compiled against. */
SEXP zuarchive_miniz_version(void)
{
    SEXP out = PROTECT(Rf_allocVector(STRSXP, 2));
    SET_STRING_ELT(out, 0, Rf_mkChar(zuar_zip_miniz_version()));
    SET_STRING_ELT(out, 1, Rf_mkChar(zuar_zip_miniz_header_version()));
    UNPROTECT(1);
    return out;
}

/* ---- Reading (roadmap Stages 2, 4 and 5) -----------------------------
 *
 * Each call opens a reader over the handle's bytes (a zuar_zip, a zuar_cfb
 * or a zuar_tar, by the handle's format), does its work and closes it, so no
 * reader, descriptor or buffer outlives the call. The work runs under
 * R_UnwindProtect: when R leaves it by a jump (an allocation failing, the
 * archive_stream() callback raising an error, a user interrupt)
 * zip_cleanup() still closes the reader, and each reader owns every buffer
 * its stream uses, so nothing leaks. Statuses go back to R, which
 * raises the conditions after C has let go of everything.
 *
 * A memory handle's raw vector is PROTECTed for the whole call: the
 * callback may release the handle, which drops the pointer's reference to
 * it, while the reader still points into its bytes. The handle's path is
 * read only to open the file. */

typedef struct {
    SEXP handle;
    SEXP name;     /* RAWSXP: the member name's UTF-8 bytes */
    SEXP callback; /* archive_stream(): the function each chunk goes to */
    SEXP rho;      /* the environment the callback is called from */
    size_t chunk;
    zuar_zip *zip;
    zuar_cfb *cfb; /* a Compound File handle's reader, instead of zip */
    zuar_tar *tar; /* a tar handle's reader, instead of zip */
    zuar_status status;
    uint64_t delivered;
} zip_call;

/* The raw vector behind a memory handle, or R_NilValue. */
static SEXP handle_raw(SEXP x)
{
    zuar_handle *h = handle_get(x);
    if (h == NULL || h->source != ZUAR_SRC_MEM) {
        return R_NilValue;
    }
    return R_ExternalPtrProtected(x);
}

/* The formats a reader may open, as a mask of 1 << zuar_format. */
#define READS_ALL ((1 << ZUAR_FORMAT_ZIP) | (1 << ZUAR_FORMAT_CFB) | \
                   (1 << ZUAR_FORMAT_TAR))
#define EXTRACTS ((1 << ZUAR_FORMAT_ZIP) | (1 << ZUAR_FORMAT_TAR))

/* Opens the handle's reader for its format: a zuar_zip, zuar_cfb or
 * zuar_tar. A format outside the mask is ZUAR_E_ARG: R refuses it first. */
static zuar_status reader_open(zip_call *c, int formats)
{
    zuar_handle *h = handle_get(c->handle);
    const unsigned char *mem = NULL;
    const char *path = NULL;
    size_t len = 0;

    if (h == NULL) {
        return ZUAR_E_CLOSED;
    }
    if ((formats & (1 << h->format)) == 0) {
        return ZUAR_E_ARG;
    }
    if (h->source == ZUAR_SRC_MEM) {
        SEXP raw = R_ExternalPtrProtected(c->handle);
        if (TYPEOF(raw) != RAWSXP) {
            return ZUAR_E_CLOSED;
        }
        mem = XLENGTH(raw) > 0 ? RAW(raw) : NULL;
        len = (size_t)XLENGTH(raw);
    } else {
        path = h->path;
    }
    if (h->format == ZUAR_FORMAT_CFB) {
        return zuar_cfb_open(&c->cfb, mem, len, path, &h->limits);
    }
    if (h->format == ZUAR_FORMAT_TAR) {
        return zuar_tar_open(&c->tar, mem, len, path, &h->limits);
    }
    return zuar_zip_open(&c->zip, mem, len, path, &h->limits);
}

static zuar_status member_find(const zip_call *c, const char *name,
                               size_t len, size_t *index)
{
    return c->cfb != NULL   ? zuar_cfb_find(c->cfb, name, len, index)
           : c->tar != NULL ? zuar_tar_find(c->tar, name, len, index)
                            : zuar_zip_find(c->zip, name, len, index);
}

static zuar_status member_check(const zip_call *c, size_t index)
{
    return c->cfb != NULL   ? zuar_cfb_check(c->cfb, index)
           : c->tar != NULL ? zuar_tar_check(c->tar, index)
                            : zuar_zip_check(c->zip, index);
}

/* The one member named by c->name, checked and ready to read. */
static zuar_status zip_member(zip_call *c, size_t *index)
{
    zuar_status st = reader_open(c, READS_ALL);
    const char *name = (const char *)RAW(c->name);
    size_t len = (size_t)XLENGTH(c->name);

    if (st == ZUAR_OK) {
        st = member_find(c, name, len, index);
    }
    if (st == ZUAR_OK) {
        st = member_check(c, *index);
    }
    return st;
}

/* The bytes a read of the member hands over: its declared size, or none
 * for a directory or a link, which have no bytes of their own in tar. */
static uint64_t member_size(const zip_call *c, size_t index)
{
    if (c->tar != NULL) {
        const zuar_tar_entry *e = zuar_tar_entry_at(c->tar, index);
        return e->type == ZUAR_TYPE_FILE ? e->size : 0;
    }
    return c->cfb != NULL ? zuar_cfb_entry_at(c->cfb, index)->size
                          : zuar_zip_entry_at(c->zip, index)->size;
}

static zuar_status member_stream(zip_call *c, size_t index, size_t chunk,
                                 zuar_sink sink, void *ctx)
{
    return c->cfb != NULL
               ? zuar_cfb_stream(c->cfb, index, chunk, sink, ctx,
                                 &c->delivered)
           : c->tar != NULL
               ? zuar_tar_stream(c->tar, index, chunk, sink, ctx,
                                 &c->delivered)
               : zuar_zip_stream(c->zip, index, chunk, sink, ctx,
                                 &c->delivered);
}

static void zip_cleanup(void *data, Rboolean jump)
{
    zip_call *c = (zip_call *)data;
    (void)jump;
    zuar_zip_close(c->zip);
    c->zip = NULL;
    zuar_cfb_close(c->cfb);
    c->cfb = NULL;
    zuar_tar_close(c->tar);
    c->tar = NULL;
}

/* list(status, value, delivered), where value is R_NilValue unless the
 * status is ZUAR_OK. */
static SEXP zip_result(zuar_status status, SEXP value, uint64_t delivered)
{
    SEXP out = PROTECT(Rf_allocVector(VECSXP, 3));
    SET_VECTOR_ELT(out, 0, Rf_ScalarInteger(status));
    SET_VECTOR_ELT(out, 1, status == ZUAR_OK ? value : R_NilValue);
    SET_VECTOR_ELT(out, 2, Rf_ScalarReal((double)delivered));
    UNPROTECT(1);
    return out;
}

static SEXP zip_run(zip_call *c, SEXP (*body)(void *))
{
    SEXP raw = PROTECT(handle_raw(c->handle));
    SEXP cont = PROTECT(R_MakeUnwindCont());
    SEXP value = PROTECT(R_UnwindProtect(body, c, zip_cleanup, c, cont));
    SEXP out = zip_result(c->status, value, c->delivered);
    (void)raw;
    UNPROTECT(3);
    return out;
}

static SEXP list_body(void *data)
{
    zip_call *c = (zip_call *)data;
    SEXP out, names;
    R_xlen_t n;
    static const char *fields[] = {"name",  "size",  "compressed",
                                   "method", "mtime", "type",
                                   "encrypted", "link"};

    c->status = reader_open(c, READS_ALL);
    if (c->status != ZUAR_OK) {
        return R_NilValue;
    }
    n = (R_xlen_t)(c->cfb != NULL   ? zuar_cfb_count(c->cfb)
                   : c->tar != NULL ? zuar_tar_count(c->tar)
                                    : zuar_zip_count(c->zip));
    out = PROTECT(Rf_allocVector(VECSXP, 8));
    names = PROTECT(Rf_allocVector(STRSXP, 8));
    for (int k = 0; k < 8; k++) {
        SET_STRING_ELT(names, k, Rf_mkChar(fields[k]));
    }
    Rf_setAttrib(out, R_NamesSymbol, names);
    SET_VECTOR_ELT(out, 0, Rf_allocVector(STRSXP, n));
    SET_VECTOR_ELT(out, 1, Rf_allocVector(REALSXP, n));
    SET_VECTOR_ELT(out, 2, Rf_allocVector(REALSXP, n));
    SET_VECTOR_ELT(out, 3, Rf_allocVector(INTSXP, n));
    SET_VECTOR_ELT(out, 4, Rf_allocVector(REALSXP, n));
    SET_VECTOR_ELT(out, 5, Rf_allocVector(INTSXP, n));
    SET_VECTOR_ELT(out, 6, Rf_allocVector(LGLSXP, n));
    SET_VECTOR_ELT(out, 7, Rf_allocVector(STRSXP, n));
    for (R_xlen_t i = 0; i < n; i++) {
        if (c->tar != NULL) {
            /* tar stores its members as they are: method 0, or -1 for a
             * sparse file, whose size is the expanded one and whose
             * compressed size the bytes the archive holds. link is the
             * target of a symbolic or hard link, used by extraction and
             * dropped by archive_list(). */
            const zuar_tar_entry *e = zuar_tar_entry_at(c->tar, (size_t)i);
            SET_STRING_ELT(VECTOR_ELT(out, 0), i,
                           Rf_mkCharLenCE(e->name, (int)e->name_len,
                                          CE_UTF8));
            REAL(VECTOR_ELT(out, 1))[i] = (double)e->size;
            REAL(VECTOR_ELT(out, 2))[i] = (double)e->stored;
            INTEGER(VECTOR_ELT(out, 3))[i] = e->sparse ? -1 : 0;
            REAL(VECTOR_ELT(out, 4))[i] = e->mtime;
            INTEGER(VECTOR_ELT(out, 5))[i] = (int)e->type;
            LOGICAL(VECTOR_ELT(out, 6))[i] = FALSE;
            SET_STRING_ELT(VECTOR_ELT(out, 7), i,
                           Rf_mkCharLenCE(e->link, (int)e->link_len,
                                          CE_UTF8));
            continue;
        }
        SET_STRING_ELT(VECTOR_ELT(out, 7), i, NA_STRING);
        if (c->cfb != NULL) {
            /* A Compound File stores its streams as they are: method 0,
             * the compressed size the size; a stream has no time of its
             * own ([MS-CFB] 2.6.3), and a zero time is none. */
            const zuar_cfb_entry *e = zuar_cfb_entry_at(c->cfb, (size_t)i);
            SET_STRING_ELT(VECTOR_ELT(out, 0), i,
                           Rf_mkCharLenCE(e->name, (int)e->name_len,
                                          CE_UTF8));
            REAL(VECTOR_ELT(out, 1))[i] = (double)e->size;
            REAL(VECTOR_ELT(out, 2))[i] = (double)e->size;
            INTEGER(VECTOR_ELT(out, 3))[i] = 0;
            REAL(VECTOR_ELT(out, 4))[i] = e->has_mtime ? e->mtime : NA_REAL;
            INTEGER(VECTOR_ELT(out, 5))[i] = (int)e->type;
            LOGICAL(VECTOR_ELT(out, 6))[i] = FALSE;
            continue;
        }
        const zuar_zip_entry *e = zuar_zip_entry_at(c->zip, (size_t)i);
        SET_STRING_ELT(VECTOR_ELT(out, 0), i,
                       Rf_mkCharLenCE(e->name, (int)e->name_len, CE_UTF8));
        REAL(VECTOR_ELT(out, 1))[i] = (double)e->size;
        REAL(VECTOR_ELT(out, 2))[i] = (double)e->compressed;
        INTEGER(VECTOR_ELT(out, 3))[i] = e->method;
        REAL(VECTOR_ELT(out, 4))[i] = e->mtime;
        INTEGER(VECTOR_ELT(out, 5))[i] = (int)e->type;
        LOGICAL(VECTOR_ELT(out, 6))[i] = e->encrypted != 0;
    }
    UNPROTECT(2);
    return out;
}

/* list(status, value, delivered): value is the members as a list of
 * columns, which R makes a data frame. */
SEXP zuarchive_zip_list(SEXP handle)
{
    zip_call c;
    memset(&c, 0, sizeof c);
    c.handle = handle;
    return zip_run(&c, list_body);
}

/* Every interrupt check goes through tick(). A test can make the n-th
 * tick from now raise an R error instead (zuarchive_test_tick), which
 * leaves the .Call by the same longjmp an interrupt takes, so the cleanup
 * an interrupt runs is testable (#59). 0 (the default) never raises. */
static int tick_raise = 0;

static void tick(void)
{
    R_CheckUserInterrupt();
    if (tick_raise > 0 && --tick_raise == 0) {
        Rf_error("zuarchive test: a tick raised, as an interrupt would");
    }
}

SEXP zuarchive_test_tick(SEXP n)
{
    tick_raise = Rf_asInteger(n) == NA_INTEGER ? 0 : Rf_asInteger(n);
    return R_NilValue;
}

typedef struct {
    unsigned char *dst;
    size_t size, pos, since;
} read_ctx;

/* Copies into the result vector; an interrupt check every 8 MiB, which
 * R_UnwindProtect makes safe. */
static int read_sink(void *ctx, const unsigned char *buf, size_t n)
{
    read_ctx *r = (read_ctx *)ctx;
    if (n > r->size - r->pos) {
        return 1;
    }
    memcpy(r->dst + r->pos, buf, n);
    r->pos += n;
    r->since += n;
    if (r->since >= ((size_t)1 << 23)) {
        r->since = 0;
        tick();
    }
    return 0;
}

static SEXP read_body(void *data)
{
    zip_call *c = (zip_call *)data;
    uint64_t size;
    read_ctx r;
    size_t index = 0;
    SEXP out;

    c->status = zip_member(c, &index);
    if (c->status != ZUAR_OK) {
        return R_NilValue;
    }
    size = member_size(c, index);
    if (size > (uint64_t)R_XLEN_T_MAX || size > (uint64_t)SIZE_MAX) {
        c->status = ZUAR_E_NOMEM;
        return R_NilValue;
    }
    out = PROTECT(Rf_allocVector(RAWSXP, (R_xlen_t)size));
    memset(&r, 0, sizeof r);
    r.dst = size > 0 ? RAW(out) : NULL;
    r.size = (size_t)size;
    c->status = member_stream(c, index, 0, read_sink, &r);
    /* A reader hands over exactly the declared size, or fails. */
    if (c->status == ZUAR_OK && r.pos != r.size) {
        c->status = ZUAR_E_MALFORMED;
    }
    UNPROTECT(1);
    return out;
}

/* list(status, value, delivered): value is the member's bytes. name is the
 * member name's UTF-8 bytes. */
SEXP zuarchive_zip_read(SEXP handle, SEXP name)
{
    zip_call c;
    if (TYPEOF(name) != RAWSXP) {
        return zip_result(ZUAR_E_ARG, R_NilValue, 0);
    }
    memset(&c, 0, sizeof c);
    c.handle = handle;
    c.name = name;
    return zip_run(&c, read_body);
}

/* Each chunk, as a new raw vector, to callback(chunk). An error there
 * leaves by a jump, which R_UnwindProtect turns into zip_cleanup(). */
static int stream_sink(void *ctx, const unsigned char *buf, size_t n)
{
    zip_call *c = (zip_call *)ctx;
    SEXP chunk = PROTECT(Rf_allocVector(RAWSXP, (R_xlen_t)n));
    SEXP call;
    memcpy(RAW(chunk), buf, n);
    call = PROTECT(Rf_lang2(c->callback, chunk));
    Rf_eval(call, c->rho);
    UNPROTECT(2);
    return 0;
}

static SEXP stream_body(void *data)
{
    zip_call *c = (zip_call *)data;
    size_t index = 0;

    c->status = zip_member(c, &index);
    if (c->status != ZUAR_OK) {
        return R_NilValue;
    }
    c->status = member_stream(c, index, c->chunk, stream_sink, c);
    return R_NilValue;
}

/* list(status, NULL, delivered): delivered counts the bytes the callback
 * was given, also when the status is a failure. chunk is a whole double
 * from 1 to INT_MAX, which R checked. */
SEXP zuarchive_zip_stream(SEXP handle, SEXP name, SEXP callback,
                          SEXP chunk, SEXP rho)
{
    zip_call c;
    if (TYPEOF(name) != RAWSXP || !Rf_isFunction(callback) ||
        TYPEOF(chunk) != REALSXP || XLENGTH(chunk) != 1 ||
        !(REAL(chunk)[0] >= 1 && REAL(chunk)[0] <= 2147483647.0) ||
        !Rf_isEnvironment(rho)) {
        return zip_result(ZUAR_E_ARG, R_NilValue, 0);
    }
    memset(&c, 0, sizeof c);
    c.handle = handle;
    c.name = name;
    c.callback = callback;
    c.rho = rho;
    c.chunk = (size_t)REAL(chunk)[0];
    return zip_run(&c, stream_body);
}

/* ---- Directory names (#54) --------------------------------------------
 *
 * For each of x (UTF-8 strings), TRUE when it is the directory of one of
 * paths: some path starts with x followed by "/". Each x is sorted as if
 * "/" were appended, with the paths, in byte order; the paths that start
 * with "x/" then come straight after it, so the first path after it
 * decides. qsort() and memcmp() cost what the bytes do whatever their
 * shared prefix: R's radix sort of strings recurses once per shared byte
 * and overflowed the C stack on a name 32767 directories deep. */
typedef struct {
    const char *p;
    size_t n;
    int x; /* 1 for an x, read with a "/" after its bytes */
    R_xlen_t at;
} pd_key;

static int pd_byte(const pd_key *k, size_t i)
{
    if (i < k->n) return (unsigned char)k->p[i];
    if (k->x && i == k->n) return '/';
    return -1;
}

static int pd_cmp(const void *va, const void *vb)
{
    const pd_key *a = va, *b = vb;
    size_t m = a->n < b->n ? a->n : b->n, i;
    int c = m > 0 ? memcmp(a->p, b->p, m) : 0;
    if (c != 0) return c < 0 ? -1 : 1;
    for (i = m;; i++) {
        int ca = pd_byte(a, i), cb = pd_byte(b, i);
        if (ca != cb) return ca < cb ? -1 : 1;
        if (ca < 0) break;
    }
    /* Equal: an x first, so a path equal to "x/" is found after it; then
     * by position, so the order does not depend on qsort(). */
    if (a->x != b->x) return a->x ? -1 : 1;
    return a->at < b->at ? -1 : (a->at > b->at);
}

SEXP zuarchive_parent_dirs(SEXP x, SEXP paths)
{
    R_xlen_t nx = XLENGTH(x), np = XLENGTH(paths), n = 0, i, next;
    pd_key *k;
    SEXP out = PROTECT(Rf_allocVector(LGLSXP, nx));
    int *o = LOGICAL(out);

    for (i = 0; i < nx; i++) o[i] = 0;
    k = (pd_key *)R_alloc((size_t)(nx + np) + 1, sizeof(pd_key));
    for (i = 0; i < nx + np; i++) {
        SEXP s = i < nx ? STRING_ELT(x, i) : STRING_ELT(paths, i - nx);
        if (s == NA_STRING) continue;
        k[n].p = CHAR(s);
        k[n].n = (size_t)LENGTH(s);
        k[n].x = i < nx;
        k[n].at = i < nx ? i : i - nx;
        n++;
    }
    if (n > 1) qsort(k, (size_t)n, sizeof(pd_key), pd_cmp);
    next = -1; /* the first path after position i, -1 for none */
    for (i = n - 1; i >= 0; i--) {
        if (!k[i].x) {
            next = i;
            continue;
        }
        if (next >= 0 && k[next].n > k[i].n && k[next].p[k[i].n] == '/' &&
            (k[i].n == 0 || memcmp(k[next].p, k[i].p, k[i].n) == 0))
            o[k[i].at] = 1;
    }
    UNPROTECT(1);
    return out;
}

/* ---- Member paths (roadmap Stage 3) ----------------------------------
 *
 * list(status, reason, path) for each of names, a list of raw vectors
 * holding member names' UTF-8 bytes: zuar_path_clean()'s status and reason,
 * and the cleaned path (UTF-8), NA where it refused. windows adds the
 * names Windows aliases. */
SEXP zuarchive_path_clean(SEXP names, SEXP windows)
{
    R_xlen_t n;
    SEXP out, status, reason, path, nm;
    int win;

    if (TYPEOF(names) != VECSXP || TYPEOF(windows) != LGLSXP ||
        XLENGTH(windows) != 1 || LOGICAL(windows)[0] == NA_LOGICAL) {
        return R_NilValue;
    }
    win = LOGICAL(windows)[0];
    n = XLENGTH(names);
    out = PROTECT(Rf_allocVector(VECSXP, 3));
    status = Rf_allocVector(INTSXP, n);
    SET_VECTOR_ELT(out, 0, status);
    reason = Rf_allocVector(INTSXP, n);
    SET_VECTOR_ELT(out, 1, reason);
    path = Rf_allocVector(STRSXP, n);
    SET_VECTOR_ELT(out, 2, path);
    nm = PROTECT(Rf_allocVector(STRSXP, 3));
    SET_STRING_ELT(nm, 0, Rf_mkChar("status"));
    SET_STRING_ELT(nm, 1, Rf_mkChar("reason"));
    SET_STRING_ELT(nm, 2, Rf_mkChar("path"));
    Rf_setAttrib(out, R_NamesSymbol, nm);
    for (R_xlen_t i = 0; i < n; i++) {
        SEXP x = VECTOR_ELT(names, i);
        size_t len, got = 0;
        zuar_path_reason why = ZUAR_PATH_OK;
        zuar_status st;
        char *buf;

        if (TYPEOF(x) != RAWSXP || XLENGTH(x) > INT_MAX - 1) {
            INTEGER(status)[i] = ZUAR_E_ARG;
            INTEGER(reason)[i] = ZUAR_PATH_OK;
            SET_STRING_ELT(path, i, NA_STRING);
            continue;
        }
        len = (size_t)XLENGTH(x);
        /* R_alloc: freed by R when the call returns, so an error in
         * mkCharLenCE leaks nothing. */
        buf = R_alloc(len + 1, 1);
        st = zuar_path_clean(len > 0 ? (const char *)RAW(x) : NULL, len, win,
                             buf, &got, &why);
        INTEGER(status)[i] = st;
        INTEGER(reason)[i] = why;
        SET_STRING_ELT(path, i,
                       st == ZUAR_OK ? Rf_mkCharLenCE(buf, (int)got, CE_UTF8)
                                     : NA_STRING);
    }
    UNPROTECT(2);
    return out;
}

/* A tick for the core: an interrupt check, safe under R_UnwindProtect. */
static void check_interrupt(void *ctx)
{
    (void)ctx;
    tick();
}

/* ---- ZIP writing (roadmap Stage 3) -----------------------------------
 *
 * One call writes the whole archive to `path` (R writes to a temporary
 * file beside the destination and renames it on success). The writer and
 * every source file it opens are released by write_cleanup() however the
 * call ends, an interrupt included. */

typedef struct {
    SEXP path, names, files, sizes, mtimes;
    int deflate;
    zuar_zipw *w;
    zuar_status status;
    R_xlen_t failed; /* 1-based member that failed, 0 for none */
    int zip64;
} write_call;

static void write_cleanup(void *data, Rboolean jump)
{
    write_call *c = (write_call *)data;
    (void)jump;
    zuar_zipw_close(c->w);
    c->w = NULL;
}

static SEXP write_body(void *data)
{
    write_call *c = (write_call *)data;
    R_xlen_t n = XLENGTH(c->names);
    uint64_t *sizes;
    size_t *lens;
    const char *path = core_path(STRING_ELT(c->path, 0));

    sizes = (uint64_t *)R_alloc(n > 0 ? (size_t)n : 1, sizeof(uint64_t));
    lens = (size_t *)R_alloc(n > 0 ? (size_t)n : 1, sizeof(size_t));
    for (R_xlen_t i = 0; i < n; i++) {
        double s = REAL(c->sizes)[i];
        sizes[i] = (uint64_t)s;
        lens[i] = (size_t)XLENGTH(VECTOR_ELT(c->names, i));
    }
    c->zip64 = zuar_zipw_needs_zip64((size_t)n, sizes, lens, c->deflate);
    c->status = zuar_zipw_open(&c->w, path, c->zip64, check_interrupt, NULL);
    for (R_xlen_t i = 0; i < n && c->status == ZUAR_OK; i++) {
        SEXP name = VECTOR_ELT(c->names, i);
        const char *src = core_path(STRING_ELT(c->files, i));
        c->status = zuar_zipw_add(c->w, (const char *)RAW(name),
                                  (size_t)XLENGTH(name), src, sizes[i],
                                  REAL(c->mtimes)[i], c->deflate);
        if (c->status != ZUAR_OK) {
            c->failed = i + 1;
        }
    }
    if (c->status == ZUAR_OK) {
        c->status = zuar_zipw_finish(c->w);
    }
    return R_NilValue;
}

/* list(status, failed, zip64): the core's status, the 1-based member it
 * failed on (0 for none or for the archive as a whole), and whether the
 * archive was written with ZIP64. The R layer has checked every argument;
 * this checks their shapes again. */
SEXP zuarchive_zip_write(SEXP path, SEXP names, SEXP files, SEXP sizes,
                         SEXP mtimes, SEXP deflate)
{
    write_call c;
    R_xlen_t n;
    SEXP cont, out;

    memset(&c, 0, sizeof c);
    c.status = ZUAR_E_ARG;
    n = TYPEOF(names) == VECSXP ? XLENGTH(names) : -1;
    if (TYPEOF(path) == STRSXP && XLENGTH(path) == 1 &&
        STRING_ELT(path, 0) != NA_STRING && n >= 0 &&
        TYPEOF(files) == STRSXP && XLENGTH(files) == n &&
        TYPEOF(sizes) == REALSXP && XLENGTH(sizes) == n &&
        TYPEOF(mtimes) == REALSXP && XLENGTH(mtimes) == n &&
        TYPEOF(deflate) == LGLSXP && XLENGTH(deflate) == 1 &&
        LOGICAL(deflate)[0] != NA_LOGICAL) {
        c.status = ZUAR_OK;
        for (R_xlen_t i = 0; i < n; i++) {
            SEXP name = VECTOR_ELT(names, i);
            double s = REAL(sizes)[i];
            if (TYPEOF(name) != RAWSXP || XLENGTH(name) == 0 ||
                STRING_ELT(files, i) == NA_STRING || !(s >= 0) ||
                s > 9007199254740992.0 || s != (double)(uint64_t)s) {
                c.status = ZUAR_E_ARG;
                break;
            }
        }
    }
    if (c.status == ZUAR_OK) {
        c.path = path;
        c.names = names;
        c.files = files;
        c.sizes = sizes;
        c.mtimes = mtimes;
        c.deflate = LOGICAL(deflate)[0];
        cont = PROTECT(R_MakeUnwindCont());
        R_UnwindProtect(write_body, &c, write_cleanup, &c, cont);
        UNPROTECT(1);
    }
    out = PROTECT(Rf_allocVector(VECSXP, 3));
    SET_VECTOR_ELT(out, 0, Rf_ScalarInteger(c.status));
    SET_VECTOR_ELT(out, 1, Rf_ScalarReal((double)c.failed));
    SET_VECTOR_ELT(out, 2, Rf_ScalarLogical(c.zip64));
    UNPROTECT(1);
    return out;
}

/* ---- Extraction (roadmap Stages 3 and 5) -----------------------------
 *
 * R has chosen the members, cleaned their paths (zuarchive_path_clean),
 * checked link targets (zuarchive_link_resolve) and refused duplicates;
 * this opens the archive once, checks every chosen member before anything
 * is written (it is still the member R listed, and the member whose bytes
 * it takes passes the reader's checks), then writes each under root, in
 * order: a directory, a file (the bytes of member `source`: its own, or
 * for a tar hard link those of the earlier member it names, copied), or a
 * symbolic link holding the target R checked. A file is created
 * exclusively; one that fails part-way is removed. */

/* What R asks for each member. */
enum { X_FILE = 0, X_DIR = 1, X_SYMLINK = 2, X_SYMLINK_DIR = 3 };

typedef struct {
    SEXP handle, root, index, names, rels, kinds, sources, targets;
    zip_call zc;     /* the archive, opened as the readers open it */
    FILE *file;      /* the member being written */
    char *file_path; /* its path, malloc'd, removed if it does not finish */
    int write_error;
    uint64_t since;
    R_xlen_t done;   /* members written */
    R_xlen_t failed; /* 1-based position in index that failed, or 0 */
} extract_call;

static void extract_cleanup(void *data, Rboolean jump)
{
    extract_call *c = (extract_call *)data;
    (void)jump;
    if (c->file != NULL) {
        fclose(c->file);
        c->file = NULL;
        if (c->file_path != NULL) {
            zuar_fs_remove(c->file_path);
        }
    }
    free(c->file_path);
    c->file_path = NULL;
    zip_cleanup(&c->zc, jump);
}

static int file_sink(void *ctx, const unsigned char *buf, size_t n)
{
    extract_call *c = (extract_call *)ctx;
    if (fwrite(buf, 1, n, c->file) != n) {
        c->write_error = 1;
        return 1;
    }
    c->since += n;
    if (c->since >= ((uint64_t)1 << 23)) {
        c->since = 0;
        tick();
    }
    return 0;
}

static zuar_status extract_one(extract_call *c, R_xlen_t i,
                               const char *root)
{
    SEXP rel = VECTOR_ELT(c->rels, i);
    const char *r = (const char *)RAW(rel);
    size_t len = (size_t)XLENGTH(rel);
    int kind = INTEGER(c->kinds)[i];
    size_t source = (size_t)INTEGER(c->sources)[i];
    zuar_status st;
    int closed;

    if (kind == X_DIR) {
        return zuar_fs_mkdirs(root, r, len, 1);
    }
    st = zuar_fs_mkdirs(root, r, len, 0);
    if (st != ZUAR_OK) {
        return st;
    }
    if (kind == X_SYMLINK || kind == X_SYMLINK_DIR) {
        SEXP t = VECTOR_ELT(c->targets, i);
        return zuar_fs_symlink(root, r, len, (const char *)RAW(t),
                               (size_t)XLENGTH(t), kind == X_SYMLINK_DIR);
    }
    c->file_path = zuar_path_join(root, r, len);
    if (c->file_path == NULL) {
        return ZUAR_E_NOMEM;
    }
    st = zuar_fs_create(c->file_path, &c->file);
    if (st != ZUAR_OK) {
        /* Nothing was created: do not remove what was there. */
        free(c->file_path);
        c->file_path = NULL;
        return st;
    }
    c->write_error = 0;
    st = member_stream(&c->zc, source, 0, file_sink, c);
    if (st == ZUAR_E_SINK && c->write_error) {
        st = ZUAR_E_WRITE;
    }
    closed = fclose(c->file);
    c->file = NULL;
    if (st == ZUAR_OK && closed != 0) {
        st = ZUAR_E_WRITE;
    }
    if (st != ZUAR_OK) {
        zuar_fs_remove(c->file_path);
    }
    free(c->file_path);
    c->file_path = NULL;
    return st;
}

/* Member k's UTF-8 name, and whether it is a file, in the open archive. */
static int member_name(const zip_call *c, size_t k, const char **name,
                       size_t *len, int *is_file)
{
    if (c->tar != NULL) {
        const zuar_tar_entry *e = zuar_tar_entry_at(c->tar, k);
        if (e == NULL) {
            return 0;
        }
        *name = e->name;
        *len = e->name_len;
        *is_file = e->type == ZUAR_TYPE_FILE;
    } else {
        const zuar_zip_entry *e = zuar_zip_entry_at(c->zip, k);
        if (e == NULL) {
            return 0;
        }
        *name = e->name;
        *len = e->name_len;
        *is_file = e->type == ZUAR_TYPE_FILE;
    }
    return 1;
}

static SEXP extract_body(void *data)
{
    extract_call *c = (extract_call *)data;
    R_xlen_t n = XLENGTH(c->index);
    const char *root = core_path(STRING_ELT(c->root, 0));
    zuar_status st;

    st = reader_open(&c->zc, EXTRACTS);
    /* Every member first: still the one R chose, and readable. */
    for (R_xlen_t i = 0; i < n && st == ZUAR_OK; i++) {
        int k = INTEGER(c->index)[i], kind = INTEGER(c->kinds)[i];
        int src = INTEGER(c->sources)[i];
        SEXP want = VECTOR_ELT(c->names, i);
        const char *name = NULL;
        size_t len = 0;
        int is_file = 0, src_file = 0;
        if (k < 0 || !member_name(&c->zc, (size_t)k, &name, &len, &is_file) ||
            len != (size_t)XLENGTH(want) ||
            (len > 0 && memcmp(name, RAW(want), len) != 0)) {
            st = ZUAR_E_CHANGED;
        } else if (kind == X_FILE) {
            if (src < 0 ||
                !member_name(&c->zc, (size_t)src, &name, &len, &src_file) ||
                !src_file) {
                st = ZUAR_E_CHANGED;
            } else {
                st = member_check(&c->zc, (size_t)src);
            }
        }
        if (st != ZUAR_OK) {
            c->failed = i + 1;
        }
    }
    for (R_xlen_t i = 0; i < n && st == ZUAR_OK; i++) {
        st = extract_one(c, i, root);
        if (st == ZUAR_OK) {
            c->done = i + 1;
        } else {
            c->failed = i + 1;
        }
    }
    c->zc.status = st;
    return R_NilValue;
}

/* list(status, done, failed): the core's status, how many of the members
 * (in the order given) were written whole, and the 1-based position of the
 * one that failed (0 for none, or for the archive as a whole). index holds
 * 0-based archive positions; names their UTF-8 names as R listed them;
 * rels their cleaned paths; kinds what to write (X_FILE, X_DIR,
 * X_SYMLINK, X_SYMLINK_DIR); sources, for a file, the 0-based position of
 * the member whose bytes it gets; targets, for a link, its target. */
SEXP zuarchive_extract(SEXP handle, SEXP root, SEXP index, SEXP names,
                       SEXP rels, SEXP kinds, SEXP sources, SEXP targets)
{
    extract_call c;
    R_xlen_t n;
    SEXP raw, cont, out;
    int ok;

    memset(&c, 0, sizeof c);
    n = TYPEOF(index) == INTSXP ? XLENGTH(index) : -1;
    ok = TYPEOF(root) == STRSXP && XLENGTH(root) == 1 &&
         STRING_ELT(root, 0) != NA_STRING && n >= 0 &&
         TYPEOF(names) == VECSXP && XLENGTH(names) == n &&
         TYPEOF(rels) == VECSXP && XLENGTH(rels) == n &&
         TYPEOF(kinds) == INTSXP && XLENGTH(kinds) == n &&
         TYPEOF(sources) == INTSXP && XLENGTH(sources) == n &&
         TYPEOF(targets) == VECSXP && XLENGTH(targets) == n;
    for (R_xlen_t i = 0; ok && i < n; i++) {
        int kind = INTEGER(kinds)[i];
        ok = TYPEOF(VECTOR_ELT(names, i)) == RAWSXP &&
             TYPEOF(VECTOR_ELT(rels, i)) == RAWSXP &&
             XLENGTH(VECTOR_ELT(rels, i)) > 0 &&
             kind >= X_FILE && kind <= X_SYMLINK_DIR &&
             TYPEOF(VECTOR_ELT(targets, i)) == RAWSXP &&
             ((kind != X_SYMLINK && kind != X_SYMLINK_DIR) ||
              XLENGTH(VECTOR_ELT(targets, i)) > 0);
    }
    c.zc.status = ok ? ZUAR_OK : ZUAR_E_ARG;
    if (ok) {
        c.handle = handle;
        c.root = root;
        c.index = index;
        c.names = names;
        c.rels = rels;
        c.kinds = kinds;
        c.sources = sources;
        c.targets = targets;
        c.zc.handle = handle;
        /* A memory handle's bytes, kept for the whole call. */
        raw = PROTECT(handle_raw(handle));
        cont = PROTECT(R_MakeUnwindCont());
        R_UnwindProtect(extract_body, &c, extract_cleanup, &c, cont);
        (void)raw;
        UNPROTECT(2);
    }
    out = PROTECT(Rf_allocVector(VECSXP, 3));
    SET_VECTOR_ELT(out, 0, Rf_ScalarInteger(c.zc.status));
    SET_VECTOR_ELT(out, 1, Rf_ScalarReal((double)c.done));
    SET_VECTOR_ELT(out, 2, Rf_ScalarReal((double)c.failed));
    UNPROTECT(1);
    return out;
}

/* ---- Link targets (roadmap Stage 5) -----------------------------------
 *
 * list(status, reason, target, resolved) for each pair of members[[i]]
 * (a cleaned member path) and targets[[i]] (its link target as stored),
 * both lists of raw UTF-8 bytes: zuar_link_resolve()'s answer, the target
 * in its plain form and the path it points to (UTF-8), NA where refused. */
SEXP zuarchive_link_resolve(SEXP members, SEXP targets, SEXP windows)
{
    R_xlen_t n;
    SEXP out, status, reason, target, resolved, nm;
    int win;

    if (TYPEOF(members) != VECSXP || TYPEOF(targets) != VECSXP ||
        XLENGTH(members) != XLENGTH(targets) || TYPEOF(windows) != LGLSXP ||
        XLENGTH(windows) != 1 || LOGICAL(windows)[0] == NA_LOGICAL) {
        return R_NilValue;
    }
    win = LOGICAL(windows)[0];
    n = XLENGTH(members);
    out = PROTECT(Rf_allocVector(VECSXP, 4));
    status = Rf_allocVector(INTSXP, n);
    SET_VECTOR_ELT(out, 0, status);
    reason = Rf_allocVector(INTSXP, n);
    SET_VECTOR_ELT(out, 1, reason);
    target = Rf_allocVector(STRSXP, n);
    SET_VECTOR_ELT(out, 2, target);
    resolved = Rf_allocVector(STRSXP, n);
    SET_VECTOR_ELT(out, 3, resolved);
    nm = PROTECT(Rf_allocVector(STRSXP, 4));
    SET_STRING_ELT(nm, 0, Rf_mkChar("status"));
    SET_STRING_ELT(nm, 1, Rf_mkChar("reason"));
    SET_STRING_ELT(nm, 2, Rf_mkChar("target"));
    SET_STRING_ELT(nm, 3, Rf_mkChar("resolved"));
    Rf_setAttrib(out, R_NamesSymbol, nm);
    for (R_xlen_t i = 0; i < n; i++) {
        SEXP m = VECTOR_ELT(members, i), t = VECTOR_ELT(targets, i);
        size_t mlen, tlen, rl = 0, sl = 0;
        zuar_path_reason why = ZUAR_PATH_OK;
        zuar_status st;
        char *rbuf, *sbuf;

        if (TYPEOF(m) != RAWSXP || TYPEOF(t) != RAWSXP ||
            XLENGTH(m) > INT_MAX / 2 || XLENGTH(t) > INT_MAX / 2) {
            INTEGER(status)[i] = ZUAR_E_ARG;
            INTEGER(reason)[i] = ZUAR_PATH_OK;
            SET_STRING_ELT(target, i, NA_STRING);
            SET_STRING_ELT(resolved, i, NA_STRING);
            continue;
        }
        mlen = (size_t)XLENGTH(m);
        tlen = (size_t)XLENGTH(t);
        /* R_alloc: freed by R when the call returns. */
        rbuf = R_alloc(tlen + 1, 1);
        sbuf = R_alloc(mlen + tlen + 2, 1);
        st = zuar_link_resolve(mlen > 0 ? (const char *)RAW(m) : NULL, mlen,
                               tlen > 0 ? (const char *)RAW(t) : NULL, tlen,
                               win, rbuf, &rl, sbuf, &sl, &why);
        INTEGER(status)[i] = st;
        INTEGER(reason)[i] = why;
        SET_STRING_ELT(target, i,
                       st == ZUAR_OK ? Rf_mkCharLenCE(rbuf, (int)rl, CE_UTF8)
                                     : NA_STRING);
        SET_STRING_ELT(resolved, i,
                       st == ZUAR_OK ? Rf_mkCharLenCE(sbuf, (int)sl, CE_UTF8)
                                     : NA_STRING);
    }
    UNPROTECT(2);
    return out;
}

/* ---- tar writing (roadmap Stage 5) -----------------------------------
 *
 * As zuarchive_zip_write(), over zuar_tarw: R writes to a temporary file
 * beside the destination and renames it on success; the writer and the
 * source file it holds are released by tar_write_cleanup() however the
 * call ends. */

typedef struct {
    SEXP path, names, files, sizes, mtimes;
    zuar_tarw *w;
    zuar_status status;
    R_xlen_t failed;
} tar_write_call;

static void tar_write_cleanup(void *data, Rboolean jump)
{
    tar_write_call *c = (tar_write_call *)data;
    (void)jump;
    zuar_tarw_close(c->w);
    c->w = NULL;
}

static SEXP tar_write_body(void *data)
{
    tar_write_call *c = (tar_write_call *)data;
    R_xlen_t n = XLENGTH(c->names);
    const char *path = core_path(STRING_ELT(c->path, 0));

    c->status = zuar_tarw_open(&c->w, path, check_interrupt, NULL);
    for (R_xlen_t i = 0; i < n && c->status == ZUAR_OK; i++) {
        SEXP name = VECTOR_ELT(c->names, i);
        const char *src = core_path(STRING_ELT(c->files, i));
        c->status = zuar_tarw_add(c->w, (const char *)RAW(name),
                                  (size_t)XLENGTH(name), src,
                                  (uint64_t)REAL(c->sizes)[i],
                                  REAL(c->mtimes)[i]);
        if (c->status != ZUAR_OK) {
            c->failed = i + 1;
        }
    }
    if (c->status == ZUAR_OK) {
        c->status = zuar_tarw_finish(c->w);
    }
    return R_NilValue;
}

/* list(status, failed): the core's status and the 1-based member it failed
 * on (0 for none or for the archive as a whole). R has checked every
 * argument; this checks their shapes again. */
SEXP zuarchive_tar_write(SEXP path, SEXP names, SEXP files, SEXP sizes,
                         SEXP mtimes)
{
    tar_write_call c;
    R_xlen_t n;
    SEXP cont, out;

    memset(&c, 0, sizeof c);
    c.status = ZUAR_E_ARG;
    n = TYPEOF(names) == VECSXP ? XLENGTH(names) : -1;
    if (TYPEOF(path) == STRSXP && XLENGTH(path) == 1 &&
        STRING_ELT(path, 0) != NA_STRING && n >= 0 &&
        TYPEOF(files) == STRSXP && XLENGTH(files) == n &&
        TYPEOF(sizes) == REALSXP && XLENGTH(sizes) == n &&
        TYPEOF(mtimes) == REALSXP && XLENGTH(mtimes) == n) {
        c.status = ZUAR_OK;
        for (R_xlen_t i = 0; i < n; i++) {
            SEXP name = VECTOR_ELT(names, i);
            double s = REAL(sizes)[i];
            if (TYPEOF(name) != RAWSXP || XLENGTH(name) == 0 ||
                STRING_ELT(files, i) == NA_STRING || !(s >= 0) ||
                s > 9007199254740992.0 || s != (double)(uint64_t)s) {
                c.status = ZUAR_E_ARG;
                break;
            }
        }
    }
    if (c.status == ZUAR_OK) {
        c.path = path;
        c.names = names;
        c.files = files;
        c.sizes = sizes;
        c.mtimes = mtimes;
        cont = PROTECT(R_MakeUnwindCont());
        R_UnwindProtect(tar_write_body, &c, tar_write_cleanup, &c, cont);
        UNPROTECT(1);
    }
    out = PROTECT(Rf_allocVector(VECSXP, 2));
    SET_VECTOR_ELT(out, 0, Rf_ScalarInteger(c.status));
    SET_VECTOR_ELT(out, 1, Rf_ScalarReal((double)c.failed));
    UNPROTECT(1);
    return out;
}

/* ---- The C interface through R's registered callables (Stage 7) ------
 *
 * R_init_zuarchive registers zuarchive_get_api() (core/zuar_api.c) as the
 * callable "zuarchive_get_api", which <zuarchive-r.h> resolves. The entry
 * points below are test probes only: they drive the interface through the
 * table R_GetCCallable() returns, as a consumer with Imports: zuarchive
 * would, so test-capi.R compares what it reads with archive_read(). No R
 * memory is allocated while an archive is open outside R_UnwindProtect,
 * whose cleanup closes the archive and frees the buffer. */

/* list(c(abi_version, struct_size, the registered table is the static
 * one, other versions are refused, sizeof the table), the default limits
 * as limits_default() gives them). */
SEXP zuarchive_capi_table(void)
{
    union {
        DL_FUNC fn;
        const zuarchive_api_v1 *(*get)(uint32_t);
    } u;
    const zuarchive_api_v1 *api;
    zuar_archive_limits lim;
    SEXP out, info, def;

    u.fn = R_GetCCallable("zuarchive", "zuarchive_get_api");
    api = u.get((uint32_t)ZUARCHIVE_ABI_VERSION);
    out = PROTECT(Rf_allocVector(VECSXP, 2));
    info = Rf_allocVector(INTSXP, 5);
    SET_VECTOR_ELT(out, 0, info);
    INTEGER(info)[0] = api == NULL ? NA_INTEGER : (int)api->abi_version;
    INTEGER(info)[1] = api == NULL ? NA_INTEGER : (int)api->struct_size;
    INTEGER(info)[2] = api == zuarchive_static_api();
    INTEGER(info)[3] = u.get((uint32_t)ZUARCHIVE_ABI_VERSION + 1) == NULL &&
                       u.get(0) == NULL;
    INTEGER(info)[4] = (int)sizeof(zuarchive_api_v1);
    def = Rf_allocVector(REALSXP, ZUAR_N_LIMITS);
    SET_VECTOR_ELT(out, 1, def);
    memset(&lim, 0, sizeof lim);
    lim.struct_size = (uint32_t)sizeof lim;
    if (api == NULL || api->limits_default(&lim) != ZUAR_OK) {
        lim.max_entries = lim.max_member = lim.max_total = lim.max_ratio =
            lim.max_name = NA_REAL;
    }
    REAL(def)[0] = lim.max_entries;
    REAL(def)[1] = lim.max_member;
    REAL(def)[2] = lim.max_total;
    REAL(def)[3] = lim.max_ratio;
    REAL(def)[4] = lim.max_name;
    UNPROTECT(1);
    return out;
}

typedef struct {
    const zuarchive_api_v1 *api;
    zuar_archive *a;
    SEXP src;      /* a raw vector or a path */
    SEXP name;     /* RAWSXP, the member name's bytes */
    int mode;      /* 0 read, 1 stream, 2 cfb_stream, 3 list, 4 pull,
                      5 pull with a short second piece (ragged's check) */
    size_t chunk;
    zuar_archive_limits limits;
    unsigned char *buf; /* malloc'd bytes read */
    size_t len, cap;
    double nchunks;
    int ragged;    /* a short chunk before the last */
    size_t last;   /* size of the last chunk */
    uint64_t delivered;
    zuar_status status;
    zuar_member *member;  /* mode 4: the member pulled */
    unsigned char *piece; /* mode 4: chunk bytes */
} capi_call;

static int capi_sink(void *ctx, const unsigned char *buf, size_t n)
{
    capi_call *c = (capi_call *)ctx;
    if (c->nchunks > 0 && c->chunk > 0 && c->last != c->chunk) {
        c->ragged = 1;
    }
    if (n > c->cap - c->len) {
        size_t cap = c->cap > 0 ? c->cap : 4096;
        unsigned char *p;
        while (n > cap - c->len) {
            cap *= 2;
        }
        p = realloc(c->buf, cap);
        if (p == NULL) {
            return 1;
        }
        c->buf = p;
        c->cap = cap;
    }
    memcpy(c->buf + c->len, buf, n);
    c->len += n;
    c->nchunks += 1;
    c->last = n;
    return 0;
}

static void capi_cleanup(void *data, Rboolean jump)
{
    capi_call *c = (capi_call *)data;
    (void)jump;
    if (c->api != NULL) {
        c->api->member_close(&c->member);
        c->api->close(&c->a);
        c->api->free_bytes(c->buf);
    }
    c->buf = NULL;
    free(c->piece);
    c->piece = NULL;
}

/* Mode 4: the member pulled with zuar_member_read() in pieces of chunk
 * bytes, each passed to capi_sink() as a stream's chunk is. Mode 5 asks
 * for one byte less the second time, so the pieces are ragged on purpose
 * and capi_sink()'s detector must say so (#60). */
static zuar_status capi_pull(capi_call *c, size_t index)
{
    zuar_status st;

    if (c->chunk == 0) {
        return ZUAR_E_ARG;
    }
    st = c->api->member_open(c->a, index, &c->member);
    if (st != ZUAR_OK) {
        return st;
    }
    c->piece = malloc(c->chunk);
    if (c->piece == NULL) {
        st = ZUAR_E_NOMEM;
    }
    while (st == ZUAR_OK) {
        size_t got = 0;
        size_t ask = c->mode == 5 && c->nchunks == 1 && c->chunk > 1
                         ? c->chunk - 1
                         : c->chunk;
        st = c->api->member_read(c->member, c->piece, ask, &got);
        if (st != ZUAR_OK || got == 0) {
            break;
        }
        if (capi_sink(c, c->piece, got) != 0) {
            st = ZUAR_E_NOMEM;
        }
    }
    c->delivered = c->len;
    c->api->member_close(&c->member);
    free(c->piece);
    c->piece = NULL;
    return st;
}

static zuar_status capi_open(capi_call *c)
{
    if (TYPEOF(c->src) == RAWSXP) {
        return c->api->open_mem(&c->a,
                                XLENGTH(c->src) > 0 ? RAW(c->src) : NULL,
                                (size_t)XLENGTH(c->src), ZUAR_FORMAT_NONE,
                                &c->limits);
    }
    return c->api->open_path(&c->a, Rf_translateCharUTF8(STRING_ELT(c->src, 0)),
                             ZUAR_FORMAT_NONE, &c->limits);
}

static SEXP capi_bytes(capi_call *c)
{
    SEXP out = PROTECT(Rf_allocVector(VECSXP, 5));
    SEXP raw;
    SET_VECTOR_ELT(out, 0, Rf_ScalarInteger(c->status));
    raw = Rf_allocVector(RAWSXP, (R_xlen_t)c->len);
    SET_VECTOR_ELT(out, 1, raw);
    if (c->len > 0) {
        memcpy(RAW(raw), c->buf, c->len);
    }
    SET_VECTOR_ELT(out, 2, Rf_ScalarReal((double)c->delivered));
    SET_VECTOR_ELT(out, 3, Rf_ScalarReal(c->nchunks));
    SET_VECTOR_ELT(out, 4, Rf_ScalarLogical(c->ragged));
    UNPROTECT(1);
    return out;
}

static SEXP capi_list(capi_call *c)
{
    size_t n = 0, i;
    SEXP out, names, sizes, types, mtimes, comp;
    zuar_archive_entry e;

    c->status = c->api->count(c->a, &n);
    out = PROTECT(Rf_allocVector(VECSXP, 6));
    names = Rf_allocVector(STRSXP, (R_xlen_t)n);
    SET_VECTOR_ELT(out, 1, names);
    sizes = Rf_allocVector(REALSXP, (R_xlen_t)n);
    SET_VECTOR_ELT(out, 2, sizes);
    comp = Rf_allocVector(REALSXP, (R_xlen_t)n);
    SET_VECTOR_ELT(out, 3, comp);
    types = Rf_allocVector(INTSXP, (R_xlen_t)n);
    SET_VECTOR_ELT(out, 4, types);
    mtimes = Rf_allocVector(REALSXP, (R_xlen_t)n);
    SET_VECTOR_ELT(out, 5, mtimes);
    for (i = 0; i < n && c->status == ZUAR_OK; i++) {
        memset(&e, 0, sizeof e);
        e.struct_size = (uint32_t)sizeof e;
        c->status = c->api->entry_at(c->a, i, &e);
        if (c->status != ZUAR_OK) {
            break;
        }
        SET_STRING_ELT(names, (R_xlen_t)i,
                       Rf_mkCharLenCE(e.name, (int)e.name_len, CE_UTF8));
        REAL(sizes)[i] = (double)e.size;
        REAL(comp)[i] = (double)e.compressed;
        INTEGER(types)[i] = (int)e.type;
        REAL(mtimes)[i] = e.has_mtime ? e.mtime : NA_REAL;
    }
    SET_VECTOR_ELT(out, 0, Rf_ScalarInteger(c->status));
    UNPROTECT(1);
    return out;
}

static SEXP capi_body(void *data)
{
    capi_call *c = (capi_call *)data;
    const char *name = (const char *)RAW(c->name);
    size_t nlen = (size_t)XLENGTH(c->name);
    size_t index = 0;

    c->status = capi_open(c);
    if (c->status == ZUAR_OK && c->mode == 3) {
        return capi_list(c);
    }
    if (c->status == ZUAR_OK && c->mode != 2) {
        c->status = c->api->find(c->a, name, nlen, &index);
    }
    if (c->status == ZUAR_OK) {
        if (c->mode == 0) {
            c->status = c->api->read(c->a, index, &c->buf, &c->len);
            c->delivered = c->len;
        } else if (c->mode == 4 || c->mode == 5) {
            c->status = capi_pull(c, index);
        } else if (c->mode == 1) {
            c->status = c->api->stream(c->a, index, c->chunk, capi_sink, c,
                                       &c->delivered);
        } else {
            c->status = c->api->cfb_stream(c->a, name, nlen, &c->buf,
                                           &c->len);
            c->delivered = c->len;
        }
    }
    /* The archive is closed before R allocates the result: a failed
     * allocation then leaks only the buffer, which the cleanup frees. */
    c->api->close(&c->a);
    return capi_bytes(c);
}

/* list(status, bytes, delivered, chunks, ragged) for modes 0 to 2, 4 and 5, or
 * list(status, name, size, compressed, type, mtime) for mode 3. src is a
 * raw vector or a path; name the member's bytes; limits five doubles. */
SEXP zuarchive_capi_read(SEXP src, SEXP name, SEXP mode, SEXP chunk,
                         SEXP limits)
{
    capi_call c;
    SEXP cont, out;

    if (!(TYPEOF(src) == RAWSXP ||
          (TYPEOF(src) == STRSXP && XLENGTH(src) == 1)) ||
        TYPEOF(name) != RAWSXP || TYPEOF(limits) != REALSXP ||
        XLENGTH(limits) != ZUAR_N_LIMITS) {
        return Rf_ScalarInteger(ZUAR_E_ARG);
    }
    memset(&c, 0, sizeof c);
    c.api = zuarchive_api();
    if (c.api == NULL) {
        return Rf_ScalarInteger(ZUAR_E_ARG);
    }
    c.src = src;
    c.name = name;
    c.mode = Rf_asInteger(mode);
    c.chunk = (size_t)Rf_asReal(chunk);
    c.limits.struct_size = (uint32_t)sizeof c.limits;
    c.limits.max_entries = REAL(limits)[0];
    c.limits.max_member = REAL(limits)[1];
    c.limits.max_total = REAL(limits)[2];
    c.limits.max_ratio = REAL(limits)[3];
    c.limits.max_name = REAL(limits)[4];
    cont = PROTECT(R_MakeUnwindCont());
    out = R_UnwindProtect(capi_body, &c, capi_cleanup, &c, cont);
    UNPROTECT(1);
    return out;
}

/* For each path (character, as R passes paths to the core): 1 when it is
 * a regular file, 0 when it is something else, NA when it cannot be
 * examined. archive_write() refuses devices, FIFOs and sockets with it
 * before opening any (#50). */
SEXP zuarchive_regular(SEXP paths)
{
    R_xlen_t n;
    SEXP out;

    if (TYPEOF(paths) != STRSXP) {
        return R_NilValue;
    }
    n = XLENGTH(paths);
    out = PROTECT(Rf_allocVector(LGLSXP, n));
    for (R_xlen_t i = 0; i < n; i++) {
        SEXP p = STRING_ELT(paths, i);
        int r = p == NA_STRING ? -1 : zuar_fs_is_regular(core_path(p));
        LOGICAL(out)[i] = r < 0 ? NA_LOGICAL : r;
    }
    UNPROTECT(1);
    return out;
}

static const R_CallMethodDef call_methods[] = {
    {"zuarchive_regular", (DL_FUNC)&zuarchive_regular, 1},
    {"zuarchive_parent_dirs", (DL_FUNC)&zuarchive_parent_dirs, 2},
    {"zuarchive_test_tick", (DL_FUNC)&zuarchive_test_tick, 1},
    {"zuarchive_path_clean", (DL_FUNC)&zuarchive_path_clean, 2},
    {"zuarchive_zip_write", (DL_FUNC)&zuarchive_zip_write, 6},
    {"zuarchive_extract", (DL_FUNC)&zuarchive_extract, 8},
    {"zuarchive_link_resolve", (DL_FUNC)&zuarchive_link_resolve, 3},
    {"zuarchive_tar_write", (DL_FUNC)&zuarchive_tar_write, 5},
    {"zuarchive_zip_list", (DL_FUNC)&zuarchive_zip_list, 1},
    {"zuarchive_zip_read", (DL_FUNC)&zuarchive_zip_read, 2},
    {"zuarchive_zip_stream", (DL_FUNC)&zuarchive_zip_stream, 5},
    {"zuarchive_detect", (DL_FUNC)&zuarchive_detect, 1},
    {"zuarchive_open", (DL_FUNC)&zuarchive_open, 4},
    {"zuarchive_handle_check", (DL_FUNC)&zuarchive_handle_check, 1},
    {"zuarchive_handle_info", (DL_FUNC)&zuarchive_handle_info, 1},
    {"zuarchive_handle_release", (DL_FUNC)&zuarchive_handle_release, 1},
    {"zuarchive_codes", (DL_FUNC)&zuarchive_codes, 0},
    {"zuarchive_miniz_version", (DL_FUNC)&zuarchive_miniz_version, 0},
    {"zuarchive_capi_table", (DL_FUNC)&zuarchive_capi_table, 0},
    {"zuarchive_capi_read", (DL_FUNC)&zuarchive_capi_read, 5},
    {NULL, NULL, 0}};

/* The only symbol zuarchive.so exports: src/Makevars builds with
 * $(C_VISIBILITY), and tools/check-symbols.sh holds it to that. */
void attribute_visible R_init_zuarchive(DllInfo *dll)
{
    R_registerRoutines(dll, NULL, call_methods, NULL, NULL);
    R_useDynamicSymbols(dll, FALSE);
    /* The C interface's one callable (inst/include/zuarchive-r.h): a table,
     * so a consumer makes one lookup, as zukomp's zukomp_get_api(). It is
     * registered by address, so nothing more is exported. */
    R_RegisterCCallable("zuarchive", "zuarchive_get_api",
                        (DL_FUNC)&zuarchive_get_api);
}
