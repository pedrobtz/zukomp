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
#include <R.h>
#include <Rinternals.h>
#include <R_ext/Rdynload.h>
#include <R_ext/Visibility.h>

#include "core/zuar_core.h"

const char *zuar_miniz_version(void);
const char *zuar_miniz_header_version(void);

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
        "ZUAR_E_CLOSED",    "ZUAR_FORMAT_NONE", "ZUAR_FORMAT_ZIP",
        "ZUAR_FORMAT_TAR",  "ZUAR_FORMAT_CFB",  "ZUAR_SNIFF_LEN"};
    static const int values[] = {
        ZUAR_OK,          ZUAR_E_ARG,       ZUAR_E_OPEN,
        ZUAR_E_READ,      ZUAR_E_NOMEM,     ZUAR_E_CHANGED,
        ZUAR_E_CLOSED,    ZUAR_FORMAT_NONE, ZUAR_FORMAT_ZIP,
        ZUAR_FORMAT_TAR,  ZUAR_FORMAT_CFB,  ZUAR_SNIFF_LEN};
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
    SET_STRING_ELT(out, 0, Rf_mkChar(zuar_miniz_version()));
    SET_STRING_ELT(out, 1, Rf_mkChar(zuar_miniz_header_version()));
    UNPROTECT(1);
    return out;
}

static const R_CallMethodDef call_methods[] = {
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
