/* The archive layer through the registered route (#208): zuarchive_api()
 * resolves R_GetCCallable("zukomp", "zuarchive_get_api"), which zukomp's
 * R_init_zukomp registers. This package has Imports and LinkingTo: zukomp
 * and nothing else, so the header coming from zukomp's include directory
 * and the callable from zukomp's DLL are both proved here.
 *
 * The static route, zuarchive_static_api() from libzukomp.a with no R
 * involved, is tools/zuarchivelink's, as zukomp_static_api() is
 * tools/zukomplink's. */
#include <string.h>

#include <zuarchive-r.h>

/* The table's ABI version and struct size, as resolved: NULL when
   zuarchive_api() returns NULL, which tests nothing beyond a mismatch. */
SEXP zukomptest_archive_api(void)
{
    const zuarchive_api_v1 *api = zuarchive_api();
    if (api == NULL) {
        return R_NilValue;
    }
    SEXP out = PROTECT(Rf_allocVector(REALSXP, 3));
    REAL(out)[0] = (double) api->abi_version;
    REAL(out)[1] = (double) api->struct_size;
    REAL(out)[2] = (double) api->abi();
    UNPROTECT(1);
    return out;
}

/* Every member of the archive in bytes, read through the table: a list of
   raw vectors named by member. Each failure raises with the table's own
   status string, after the archive and any member bytes are released. */
SEXP zukomptest_archive_members(SEXP bytes)
{
    const zuarchive_api_v1 *api = zuarchive_api();
    if (api == NULL) {
        Rf_error("zukomptest: zuarchive_api() returned NULL");
    }
    zuar_archive *a = NULL;
    zuar_status st = api->open_mem(&a, RAW(bytes), (size_t) XLENGTH(bytes),
                                   ZUAR_FORMAT_NONE, NULL);
    if (st != ZUAR_OK) {
        Rf_error("zukomptest: open_mem: %s", api->status_string(st));
    }
    size_t n = 0;
    st = api->count(a, &n);
    if (st != ZUAR_OK) {
        api->close(&a);
        Rf_error("zukomptest: count: %s", api->status_string(st));
    }
    /* The archive, and a member's bytes while they are copied, are native
       memory an R allocation failure would leak by longjmp. This fixture
       accepts that leak: its tests never run out of memory, and zukomp's
       own entry points (src/zuarchive.c) are where the unwind is guarded. */
    SEXP out = PROTECT(Rf_allocVector(VECSXP, (R_xlen_t) n));
    SEXP names = PROTECT(Rf_allocVector(STRSXP, (R_xlen_t) n));
    for (size_t i = 0; i < n; i++) {
        zuar_archive_entry e;
        memset(&e, 0, sizeof(e));
        e.struct_size = (uint32_t) sizeof(e);
        st = api->entry_at(a, i, &e);
        if (st != ZUAR_OK) {
            api->close(&a);
            Rf_error("zukomptest: entry_at: %s", api->status_string(st));
        }
        SET_STRING_ELT(names, (R_xlen_t) i,
                       Rf_mkCharLenCE(e.name, (int) e.name_len, CE_UTF8));
        if (e.type != ZUAR_TYPE_FILE) {
            SET_VECTOR_ELT(out, (R_xlen_t) i, R_NilValue);
            continue;
        }
        unsigned char *buf = NULL;
        size_t len = 0;
        st = api->read(a, i, &buf, &len);
        if (st != ZUAR_OK) {
            api->close(&a);
            Rf_error("zukomptest: read: %s", api->status_string(st));
        }
        /* free_bytes() is the table's own deallocator: the bytes were
           allocated inside zukomp's DLL. */
        SEXP raw = Rf_allocVector(RAWSXP, (R_xlen_t) len);
        if (len > 0) {
            memcpy(RAW(raw), buf, len);
        }
        api->free_bytes(buf);
        SET_VECTOR_ELT(out, (R_xlen_t) i, raw);
    }
    api->close(&a);
    Rf_setAttrib(out, R_NamesSymbol, names);
    UNPROTECT(2);
    return out;
}
