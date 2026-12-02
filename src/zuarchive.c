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
#include <string.h>

#include <R.h>
#include <Rinternals.h>
#include <R_ext/Rdynload.h>
#include <R_ext/Visibility.h>

#include "core/zuar_core.h"
#include "core/zuar_zip.h"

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
    if (TYPEOF(x) == RAWSXP) {
        return status_format(ZUAR_OK,
                             zuar_detect(RAW(x), (size_t)XLENGTH(x)));
    }
    if (TYPEOF(x) == STRSXP && XLENGTH(x) == 1 &&
        STRING_ELT(x, 0) != NA_STRING) {
        unsigned char head[ZUAR_SNIFF_LEN];
        size_t got = 0;
        const char *path = Rf_translateChar(STRING_ELT(x, 0));
        zuar_status st = zuar_read_head(path, head, sizeof head, &got);
        return status_format(st, st == ZUAR_OK ? zuar_detect(head, got)
                                               : ZUAR_FORMAT_NONE);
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
        path = Rf_translateChar(STRING_ELT(src, 0));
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
        SET_VECTOR_ELT(out, 2, Rf_mkString(h->path));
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
        "ZUAR_E_LIMIT_NAME", "ZUAR_E_SINK",     "ZUAR_FORMAT_NONE",
        "ZUAR_FORMAT_ZIP",  "ZUAR_FORMAT_TAR",  "ZUAR_FORMAT_CFB",
        "ZUAR_SNIFF_LEN",   "ZUAR_TYPE_FILE",   "ZUAR_TYPE_DIR",
        "ZUAR_TYPE_SYMLINK"};
    static const int values[] = {
        ZUAR_OK,          ZUAR_E_ARG,       ZUAR_E_OPEN,
        ZUAR_E_READ,      ZUAR_E_NOMEM,     ZUAR_E_CHANGED,
        ZUAR_E_CLOSED,    ZUAR_E_MALFORMED, ZUAR_E_ENCRYPTED,
        ZUAR_E_UNSUPPORTED, ZUAR_E_CRC,     ZUAR_E_NO_MEMBER,
        ZUAR_E_DUPLICATE, ZUAR_E_NAME,      ZUAR_E_LIMIT_ENTRIES,
        ZUAR_E_LIMIT_MEMBER, ZUAR_E_LIMIT_TOTAL, ZUAR_E_LIMIT_RATIO,
        ZUAR_E_LIMIT_NAME, ZUAR_E_SINK,     ZUAR_FORMAT_NONE,
        ZUAR_FORMAT_ZIP,  ZUAR_FORMAT_TAR,  ZUAR_FORMAT_CFB,
        ZUAR_SNIFF_LEN,   ZUAR_TYPE_FILE,   ZUAR_TYPE_DIR,
        ZUAR_TYPE_SYMLINK};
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

/* ---- ZIP reading (roadmap Stage 2) -----------------------------------
 *
 * Each call opens a zuar_zip over the handle's bytes, does its work and
 * closes it, so no reader, descriptor or buffer outlives the call. The work
 * runs under R_UnwindProtect: when R leaves it by a jump (an allocation
 * failing, the archive_stream() callback raising an error, a user
 * interrupt) zip_cleanup() still closes the reader, and zuar_zip owns every
 * buffer its stream uses, so nothing leaks. Statuses go back to R, which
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

static zuar_status zip_open_handle(zip_call *c)
{
    zuar_handle *h = handle_get(c->handle);

    if (h == NULL) {
        return ZUAR_E_CLOSED;
    }
    if (h->format != ZUAR_FORMAT_ZIP) {
        return ZUAR_E_ARG;
    }
    if (h->source == ZUAR_SRC_MEM) {
        SEXP raw = R_ExternalPtrProtected(c->handle);
        if (TYPEOF(raw) != RAWSXP) {
            return ZUAR_E_CLOSED;
        }
        return zuar_zip_open(&c->zip, XLENGTH(raw) > 0 ? RAW(raw) : NULL,
                             (size_t)XLENGTH(raw), NULL, &h->limits);
    }
    return zuar_zip_open(&c->zip, NULL, 0, h->path, &h->limits);
}

/* The one member named by c->name, checked and ready to read. */
static zuar_status zip_member(zip_call *c, size_t *index)
{
    zuar_status st = zip_open_handle(c);
    if (st == ZUAR_OK) {
        st = zuar_zip_find(c->zip, (const char *)RAW(c->name),
                           (size_t)XLENGTH(c->name), index);
    }
    if (st == ZUAR_OK) {
        st = zuar_zip_check(c->zip, *index);
    }
    return st;
}

static void zip_cleanup(void *data, Rboolean jump)
{
    zip_call *c = (zip_call *)data;
    (void)jump;
    zuar_zip_close(c->zip);
    c->zip = NULL;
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
                                   "encrypted"};

    c->status = zip_open_handle(c);
    if (c->status != ZUAR_OK) {
        return R_NilValue;
    }
    n = (R_xlen_t)zuar_zip_count(c->zip);
    out = PROTECT(Rf_allocVector(VECSXP, 7));
    names = PROTECT(Rf_allocVector(STRSXP, 7));
    for (int k = 0; k < 7; k++) {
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
    for (R_xlen_t i = 0; i < n; i++) {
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
        R_CheckUserInterrupt();
    }
    return 0;
}

static SEXP read_body(void *data)
{
    zip_call *c = (zip_call *)data;
    const zuar_zip_entry *e;
    read_ctx r;
    size_t index = 0;
    SEXP out;

    c->status = zip_member(c, &index);
    if (c->status != ZUAR_OK) {
        return R_NilValue;
    }
    e = zuar_zip_entry_at(c->zip, index);
    if (e->size > (uint64_t)R_XLEN_T_MAX || e->size > (uint64_t)SIZE_MAX) {
        c->status = ZUAR_E_NOMEM;
        return R_NilValue;
    }
    out = PROTECT(Rf_allocVector(RAWSXP, (R_xlen_t)e->size));
    memset(&r, 0, sizeof r);
    r.dst = e->size > 0 ? RAW(out) : NULL;
    r.size = (size_t)e->size;
    c->status = zuar_zip_stream(c->zip, index, 0, read_sink, &r,
                                &c->delivered);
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
    c->status = zuar_zip_stream(c->zip, index, c->chunk, stream_sink, c,
                                &c->delivered);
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

static const R_CallMethodDef call_methods[] = {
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
    {NULL, NULL, 0}};

/* The only symbol zuarchive.so exports: src/Makevars builds with
 * $(C_VISIBILITY), and tools/check-symbols.sh holds it to that. */
void attribute_visible R_init_zuarchive(DllInfo *dll)
{
    R_registerRoutines(dll, NULL, call_methods, NULL, NULL);
    R_useDynamicSymbols(dll, FALSE);
}
