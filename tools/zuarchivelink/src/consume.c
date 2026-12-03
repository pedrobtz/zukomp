/* A consumer of zuarchive's C interface through libzuarchive.a: it calls
 * the zuar_archive_*() functions by name, linked statically, and checks
 * that zuarchive_static_api() serves the same functions. Every entry point
 * returns a value or an integer status; R/link.R raises. No R memory is
 * allocated while an archive is open outside R_UnwindProtect, whose cleanup
 * closes the archive and frees the buffer. */
#define R_NO_REMAP
#include <stdlib.h>
#include <string.h>

#include <R.h>
#include <Rinternals.h>
#include <R_ext/Rdynload.h>
#include <R_ext/Visibility.h>

#include <zuarchive.h>

typedef struct {
    SEXP src, name;
    int mode; /* 0 read, 1 stream, 2 cfb_stream, 3 list */
    size_t chunk;
    zuar_archive *a;
    unsigned char *buf;
    size_t len, cap;
    zuar_status status;
} call;

static int sink(void *ctx, const unsigned char *b, size_t n)
{
    call *c = (call *)ctx;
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
    memcpy(c->buf + c->len, b, n);
    c->len += n;
    return 0;
}

static void cleanup(void *data, Rboolean jump)
{
    call *c = (call *)data;
    (void)jump;
    zuar_archive_close(&c->a);
    zuar_archive_free_bytes(c->buf);
    c->buf = NULL;
}

static SEXP body(void *data)
{
    call *c = (call *)data;
    size_t index = 0, n = 0, i;
    SEXP out;

    if (TYPEOF(c->src) == RAWSXP) {
        c->status = zuar_archive_open_mem(
            &c->a, XLENGTH(c->src) > 0 ? RAW(c->src) : NULL,
            (size_t)XLENGTH(c->src), ZUAR_FORMAT_NONE, NULL);
    } else {
        c->status = zuar_archive_open_path(
            &c->a, Rf_translateChar(STRING_ELT(c->src, 0)), ZUAR_FORMAT_NONE,
            NULL);
    }
    if (c->status != ZUAR_OK) {
        return Rf_ScalarInteger(c->status);
    }
    if (c->mode == 3) {
        zuar_archive_entry e;
        c->status = zuar_archive_count(c->a, &n);
        out = PROTECT(Rf_allocVector(STRSXP, (R_xlen_t)n));
        for (i = 0; i < n && c->status == ZUAR_OK; i++) {
            e.struct_size = (uint32_t)sizeof e;
            c->status = zuar_archive_entry_at(c->a, i, &e);
            if (c->status == ZUAR_OK) {
                SET_STRING_ELT(out, (R_xlen_t)i,
                               Rf_mkCharLenCE(e.name, (int)e.name_len,
                                              CE_UTF8));
            }
        }
        UNPROTECT(1);
        return c->status == ZUAR_OK ? out : Rf_ScalarInteger(c->status);
    }
    if (c->mode == 2) {
        c->status = zuar_archive_cfb_stream(c->a, (const char *)RAW(c->name),
                                            (size_t)XLENGTH(c->name),
                                            &c->buf, &c->len);
    } else {
        c->status = zuar_archive_find(c->a, (const char *)RAW(c->name),
                                      (size_t)XLENGTH(c->name), &index);
        if (c->status == ZUAR_OK && c->mode == 0) {
            c->status = zuar_archive_read(c->a, index, &c->buf, &c->len);
        } else if (c->status == ZUAR_OK) {
            c->status = zuar_archive_stream(c->a, index, c->chunk, sink, c,
                                            NULL);
        }
    }
    zuar_archive_close(&c->a);
    if (c->status != ZUAR_OK) {
        return Rf_ScalarInteger(c->status);
    }
    out = Rf_allocVector(RAWSXP, (R_xlen_t)c->len);
    if (c->len > 0) {
        memcpy(RAW(out), c->buf, c->len);
    }
    return out;
}

static SEXP run(SEXP src, SEXP name, int mode, size_t chunk)
{
    call c;
    SEXP cont, out;

    memset(&c, 0, sizeof c);
    c.src = src;
    c.name = name;
    c.mode = mode;
    c.chunk = chunk;
    cont = PROTECT(R_MakeUnwindCont());
    out = R_UnwindProtect(body, &c, cleanup, &c, cont);
    UNPROTECT(1);
    return out;
}

SEXP zl_list(SEXP src)
{
    return run(src, R_NilValue, 3, 0);
}

SEXP zl_read(SEXP src, SEXP name, SEXP chunk)
{
    double ch = Rf_asReal(chunk);
    if (ISNA(ch)) {
        return run(src, name, 0, 0);
    }
    return run(src, name, 1, (size_t)ch);
}

SEXP zl_cfb_stream(SEXP src, SEXP name)
{
    return run(src, name, 2, 0);
}

/* c(abi_version, struct_size == sizeof, every slot the function of its
 * name, zuar_status_string(ZUAR_E_CLOSED) non-empty). */
SEXP zl_table(void)
{
    const zuarchive_api_v1 *api = zuarchive_static_api();
    SEXP out = PROTECT(Rf_allocVector(INTSXP, 4));
    INTEGER(out)[0] = (int)api->abi_version;
    INTEGER(out)[1] = api->struct_size == sizeof(zuarchive_api_v1);
    INTEGER(out)[2] =
        api->abi == zuar_archive_abi_version &&
        api->limits_default == zuar_archive_limits_default &&
        api->open_mem == zuar_archive_open_mem &&
        api->open_path == zuar_archive_open_path &&
        api->close == zuar_archive_close &&
        api->format == zuar_archive_format &&
        api->count == zuar_archive_count &&
        api->entry_at == zuar_archive_entry_at &&
        api->find == zuar_archive_find && api->read == zuar_archive_read &&
        api->stream == zuar_archive_stream &&
        api->cfb_stream == zuar_archive_cfb_stream &&
        api->free_bytes == zuar_archive_free_bytes &&
        api->status_string == zuar_status_string;
    INTEGER(out)[3] = zuar_status_string(ZUAR_E_CLOSED)[0] != '\0';
    UNPROTECT(1);
    return out;
}

SEXP zl_status_string(SEXP status)
{
    return Rf_mkString(zuar_status_string((zuar_status)Rf_asInteger(status)));
}

static const R_CallMethodDef methods[] = {
    {"zl_list", (DL_FUNC)&zl_list, 1},
    {"zl_read", (DL_FUNC)&zl_read, 3},
    {"zl_cfb_stream", (DL_FUNC)&zl_cfb_stream, 2},
    {"zl_table", (DL_FUNC)&zl_table, 0},
    {"zl_status_string", (DL_FUNC)&zl_status_string, 1},
    {NULL, NULL, 0}};

void attribute_visible R_init_zuarchivelink(DllInfo *dll)
{
    R_registerRoutines(dll, NULL, methods, NULL, NULL);
    R_useDynamicSymbols(dll, FALSE);
}
