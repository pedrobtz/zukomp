/* Consumes zukomp exactly as zuxlsx and zuarchive do: miniz's own ZIP reader
 * and writer, off the LinkingTo include path, linked statically out of
 * zukomp's installed libzukomp.a.
 * Nothing here includes zukomp.h, calls zu_*, or touches zukomp's namespace.
 *
 * The reader's three entry points fail in different ways, on purpose:
 *
 *   C_miniz_version   a real call, not a macro, so the archive has to supply
 *                     a definition for it. On Linux and Windows a dropped
 *                     PKG_LIBS therefore fails at link time. On macOS it does
 *                     not -- R links with -undefined dynamic_lookup and the
 *                     loader quietly satisfies mz_* from whatever miniz is
 *                     already in the process -- which is why
 *                     tools/check-linking.sh checks nm -u as well.
 *   C_zip_members     reads the central directory. m_time is the field that
 *                     matters: src/Makevars compiles this archive with
 *                     -UMINIZ_NO_TIME so a consumer compiling miniz.h at its
 *                     defaults reads the field it thinks it is reading. Had
 *                     the archive kept the trim, mz_zip_archive_file_stat
 *                     would end in m_padding instead, the two would still be
 *                     the same size, and nothing miniz reports would say so.
 *   C_zip_extract     drives the extraction iterator at a caller-chosen chunk
 *                     size. A pull-style reader such as xlsxio needs exactly
 *                     this, and it is the reason a downstream package links
 *                     this archive rather than going through the codec
 *                     registry. A wrongly built archive shows up here, at
 *                     run time.
 *   C_zip_write       the ZIP writer (#174), which zuarchive links: to a
 *                     heap block or through a write callback, members whole
 *                     or through a read callback, with given times or none.
 *   C_zip_read_mem    reads such an archive back from memory, member by
 *                     member, so the round trip needs no file.
 */

#define R_NO_REMAP
#include <R.h>
#include <Rinternals.h>
#include <R_ext/Rdynload.h>

#include <miniz.h>

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

/* Ceilings on anything the archive's central directory claims. Both numbers
 * are read out of the input, and zukomp's own rule is that a size claimed by
 * the input never sizes a buffer unbounded -- the fixture has no licence to
 * be sloppier about that than the package it is testing. 16 MiB is the cap
 * the fuzz targets use. */
#define ZL_MAX_OUTPUT  (16u * 1024u * 1024u)
#define ZL_MAX_MEMBERS 1024u

/* Every helper below opens, works and closes without allocating R memory in
 * between. That is deliberate: Rf_error() and Rf_allocVector()'s own failure
 * path both longjmp, and either one firing while an mz_zip_archive is open
 * would leak its internal state and, on the reader-from-file path, an open
 * FILE*. So each entry point runs a sizing pass, allocates, then runs a
 * filling pass, and raises nothing while a handle is live. */

static const char *zl_last_error(mz_zip_archive *zip)
{
    return mz_zip_get_error_string(mz_zip_get_last_error(zip));
}

/* Sizing pass: how many members, and does the archive open at all. */
static int zl_count(const char *path, mz_uint *out_n, const char **err)
{
    mz_zip_archive zip;
    memset(&zip, 0, sizeof(zip));

    if (!mz_zip_reader_init_file(&zip, path, 0)) {
        *err = zl_last_error(&zip);
        mz_zip_reader_end(&zip);
        return 0;
    }
    *out_n = mz_zip_reader_get_num_files(&zip);
    mz_zip_reader_end(&zip);

    if (*out_n > ZL_MAX_MEMBERS) {
        *err = "archive claims more members than this fixture will read";
        return 0;
    }
    return 1;
}

SEXP C_zip_members(SEXP path_)
{
    const char *path = CHAR(STRING_ELT(path_, 0));
    const char *err = NULL;
    mz_zip_archive zip;
    mz_uint n = 0, i;
    SEXP name, usize, csize, mtime, ans, nms;

    if (!zl_count(path, &n, &err)) {
        Rf_error("zukomplink: %s", err);
    }

    name  = PROTECT(Rf_allocVector(STRSXP,  (R_xlen_t) n));
    usize = PROTECT(Rf_allocVector(REALSXP, (R_xlen_t) n));
    csize = PROTECT(Rf_allocVector(REALSXP, (R_xlen_t) n));
    mtime = PROTECT(Rf_allocVector(REALSXP, (R_xlen_t) n));

    /* Filling pass. No R allocation from here until the reader is closed. */
    memset(&zip, 0, sizeof(zip));
    if (!mz_zip_reader_init_file(&zip, path, 0)) {
        err = zl_last_error(&zip);
        mz_zip_reader_end(&zip);
        UNPROTECT(4);
        Rf_error("zukomplink: %s", err);
    }

    for (i = 0; i < n; i++) {
        mz_zip_archive_file_stat st;
        if (!mz_zip_reader_file_stat(&zip, i, &st)) {
            err = zl_last_error(&zip);
            break;
        }
        SET_STRING_ELT(name, (R_xlen_t) i, Rf_mkChar(st.m_filename));
        REAL(usize)[i] = (double) st.m_uncomp_size;
        REAL(csize)[i] = (double) st.m_comp_size;
        /* m_time, not m_padding: see the header comment. */
        REAL(mtime)[i] = (double) st.m_time;
    }
    mz_zip_reader_end(&zip);

    if (err != NULL) {
        UNPROTECT(4);
        Rf_error("zukomplink: %s", err);
    }

    ans = PROTECT(Rf_allocVector(VECSXP, 4));
    SET_VECTOR_ELT(ans, 0, name);
    SET_VECTOR_ELT(ans, 1, usize);
    SET_VECTOR_ELT(ans, 2, csize);
    SET_VECTOR_ELT(ans, 3, mtime);
    nms = PROTECT(Rf_allocVector(STRSXP, 4));
    SET_STRING_ELT(nms, 0, Rf_mkChar("name"));
    SET_STRING_ELT(nms, 1, Rf_mkChar("uncomp_size"));
    SET_STRING_ELT(nms, 2, Rf_mkChar("comp_size"));
    SET_STRING_ELT(nms, 3, Rf_mkChar("mtime"));
    Rf_setAttrib(ans, R_NamesSymbol, nms);

    UNPROTECT(6);
    return ans;
}

/* Sizing pass for one member: locate it and read its declared size. */
static int zl_locate(const char *path, const char *name, mz_uint *out_index,
                     mz_uint64 *out_size, const char **err)
{
    mz_zip_archive zip;
    mz_zip_archive_file_stat st;

    memset(&zip, 0, sizeof(zip));
    if (!mz_zip_reader_init_file(&zip, path, 0)) {
        *err = zl_last_error(&zip);
        mz_zip_reader_end(&zip);
        return 0;
    }
    if (!mz_zip_reader_locate_file_v2(&zip, name, NULL,
                                      MZ_ZIP_FLAG_CASE_SENSITIVE, out_index)) {
        *err = "no such member in the archive";
        mz_zip_reader_end(&zip);
        return 0;
    }
    if (!mz_zip_reader_file_stat(&zip, *out_index, &st)) {
        *err = zl_last_error(&zip);
        mz_zip_reader_end(&zip);
        return 0;
    }
    mz_zip_reader_end(&zip);

    if (st.m_uncomp_size > (mz_uint64) ZL_MAX_OUTPUT) {
        *err = "member claims to decompress past this fixture's output cap";
        return 0;
    }
    *out_size = st.m_uncomp_size;
    return 1;
}

SEXP C_zip_extract(SEXP path_, SEXP name_, SEXP chunk_)
{
    const char *path = CHAR(STRING_ELT(path_, 0));
    const char *name = CHAR(STRING_ELT(name_, 0));
    int chunk_arg = Rf_asInteger(chunk_);
    const char *err = NULL;
    mz_zip_archive zip;
    mz_zip_reader_extract_iter_state *iter;
    mz_uint index = 0;
    mz_uint64 want = 0;
    size_t chunk, total = 0;
    SEXP ans;

    if (!zl_locate(path, name, &index, &want, &err)) {
        Rf_error("zukomplink: %s", err);
    }

    /* 0 means "whatever is left", which is the unchunked path. Anything else
     * is taken literally, down to 1 byte per call: a reader that only works
     * when it is handed the whole member at once is not a streaming reader,
     * and that is the property this fixture exists to hold. */
    chunk = (chunk_arg > 0) ? (size_t) chunk_arg : (size_t) want;
    if (chunk == 0) chunk = 1;

    ans = PROTECT(Rf_allocVector(RAWSXP, (R_xlen_t) want));

    /* No R allocation from here until the reader is closed. */
    memset(&zip, 0, sizeof(zip));
    if (!mz_zip_reader_init_file(&zip, path, 0)) {
        err = zl_last_error(&zip);
        mz_zip_reader_end(&zip);
        UNPROTECT(1);
        Rf_error("zukomplink: %s", err);
    }

    iter = mz_zip_reader_extract_iter_new(&zip, index, 0);
    if (iter == NULL) {
        err = zl_last_error(&zip);
        mz_zip_reader_end(&zip);
        UNPROTECT(1);
        Rf_error("zukomplink: %s", err);
    }

    for (;;) {
        size_t room = (size_t) want - total;
        size_t ask = (room < chunk) ? room : chunk;
        size_t got;
        if (ask == 0) break;
        got = mz_zip_reader_extract_iter_read(iter, RAW(ans) + total, ask);
        if (got == 0) break;
        total += got;
    }

    /* iter_free is what runs the CRC-32 check and reports a mismatch, so its
     * return value is the decode's verdict and must not be discarded. */
    if (!mz_zip_reader_extract_iter_free(iter)) {
        err = "member failed its CRC-32 check";
    }
    mz_zip_reader_end(&zip);

    if (err == NULL && total != (size_t) want) {
        err = "member decompressed to a different size than it declared";
    }
    if (err != NULL) {
        UNPROTECT(1);
        Rf_error("zukomplink: %s", err);
    }

    UNPROTECT(1);
    return ans;
}

/* ---------------------------------------------------------------------------
 * The writer (#174): mz_zip_writer_*, which the archive carries for
 * zuarchive. Members are added from memory (mz_zip_writer_add_mem_ex_v2) or
 * pulled through a read callback (mz_zip_writer_add_read_buf_callback, which
 * writes data descriptors), and the archive goes to a heap block
 * (mz_zip_writer_init_heap) or out through a write callback
 * (mz_zip_writer_init_v2 with m_pWrite). zuarchive needs the last two.
 *
 * mtime NA means "no time given", which with MINIZ_NO_CLOCK in the archive
 * must not read the clock. Any other value is a time_t, converted in UTC.
 *
 * Same rule as the reader above: no R allocation while a writer is live. The
 * writer works on malloc'd memory; the raw vector is allocated after
 * mz_zip_writer_end(), and the inputs are only read (CHAR(), RAW()). */

typedef struct {
    unsigned char *buf;
    size_t size, cap;
    int failed;
} zl_sink;

/* m_pWrite: miniz may write at any offset it has written before (the read
 * callback path seeks back to finish a local header), so the sink is a
 * random-access buffer, not an append-only one. */
static size_t zl_sink_write(void *opaque, mz_uint64 ofs, const void *src, size_t n)
{
    zl_sink *s = (zl_sink *) opaque;
    size_t end;

    if (ofs > (mz_uint64) ZL_MAX_OUTPUT || n > (size_t) ZL_MAX_OUTPUT) {
        s->failed = 1;
        return 0;
    }
    end = (size_t) ofs + n;
    if (end > (size_t) ZL_MAX_OUTPUT) {
        s->failed = 1;
        return 0;
    }
    if (end > s->cap) {
        size_t cap = s->cap ? s->cap : 256;
        unsigned char *p;
        while (cap < end) cap *= 2;
        p = (unsigned char *) realloc(s->buf, cap);
        if (p == NULL) {
            s->failed = 1;
            return 0;
        }
        s->buf = p;
        s->cap = cap;
    }
    memcpy(s->buf + ofs, src, n);
    if (end > s->size) s->size = end;
    return n;
}

typedef struct {
    const unsigned char *data;
    size_t size;
} zl_source;

static size_t zl_source_read(void *opaque, mz_uint64 ofs, void *dst, size_t n)
{
    zl_source *s = (zl_source *) opaque;
    size_t left;

    if (ofs >= (mz_uint64) s->size) return 0;
    left = s->size - (size_t) ofs;
    if (n > left) n = left;
    memcpy(dst, s->data + ofs, n);
    return n;
}

SEXP C_zip_write(SEXP names_, SEXP data_, SEXP mtime_, SEXP level_,
                 SEXP sink_, SEXP add_)
{
    R_xlen_t n = XLENGTH(names_), i;
    int level = Rf_asInteger(level_);
    int to_callback = Rf_asInteger(sink_);
    int via_read_callback = Rf_asInteger(add_);
    const char *err = NULL;
    mz_zip_archive zip;
    zl_sink sink = {NULL, 0, 0, 0};
    void *heap = NULL;
    size_t heap_size = 0;
    const unsigned char *out;
    size_t out_size;
    SEXP ans;

    if (XLENGTH(data_) != n || XLENGTH(mtime_) != n) {
        Rf_error("zukomplink: names, data and mtime differ in length");
    }

    memset(&zip, 0, sizeof(zip));
    if (to_callback) {
        zip.m_pWrite = zl_sink_write;
        zip.m_pIO_opaque = &sink;
        if (!mz_zip_writer_init_v2(&zip, 0, 0)) err = zl_last_error(&zip);
    } else {
        if (!mz_zip_writer_init_heap(&zip, 0, 0)) err = zl_last_error(&zip);
    }
    if (err != NULL) {
        free(sink.buf);
        Rf_error("zukomplink: %s", err);
    }

    for (i = 0; i < n && err == NULL; i++) {
        const char *name = CHAR(STRING_ELT(names_, i));
        SEXP raw = VECTOR_ELT(data_, i);
        double when = REAL(mtime_)[i];
        MZ_TIME_T t = 0;
        MZ_TIME_T *pt = NULL;
        mz_bool ok;

        if (!ISNAN(when)) {
            t = (MZ_TIME_T) when;
            pt = &t;
        }
        if (via_read_callback) {
            zl_source src;
            src.data = RAW(raw);
            src.size = (size_t) XLENGTH(raw);
            ok = mz_zip_writer_add_read_buf_callback(
                &zip, name, zl_source_read, &src, (mz_uint64) src.size, pt,
                NULL, 0, (mz_uint) level, NULL, 0, NULL, 0);
        } else {
            ok = mz_zip_writer_add_mem_ex_v2(
                &zip, name, RAW(raw), (size_t) XLENGTH(raw), NULL, 0,
                (mz_uint) level, 0, 0, pt, NULL, 0, NULL, 0);
        }
        if (!ok) err = zl_last_error(&zip);
    }

    if (err == NULL) {
        mz_bool ok = to_callback
            ? mz_zip_writer_finalize_archive(&zip)
            : mz_zip_writer_finalize_heap_archive(&zip, &heap, &heap_size);
        if (!ok) err = zl_last_error(&zip);
    }
    if (!mz_zip_writer_end(&zip) && err == NULL) {
        err = zl_last_error(&zip);
    }
    if (err == NULL && sink.failed) {
        err = "the write callback refused the archive";
    }
    if (err != NULL) {
        free(sink.buf);
        mz_free(heap);
        Rf_error("zukomplink: %s", err);
    }

    out = to_callback ? sink.buf : (const unsigned char *) heap;
    out_size = to_callback ? sink.size : heap_size;

    /* The writer is closed; only now may R allocate. If this allocation
     * fails it longjmps past the free() below and leaks the archive bytes,
     * a few hundred of them: an external pointer to guard them is more
     * than a test fixture needs. */
    ans = PROTECT(Rf_allocVector(RAWSXP, (R_xlen_t) out_size));
    if (out_size > 0) memcpy(RAW(ans), out, out_size);
    free(sink.buf);
    mz_free(heap);
    UNPROTECT(1);
    return ans;
}

/* Reads an archive from memory, every member whole, with what the central
 * directory says about it: name, bytes, CRC-32, method and m_time. The
 * reader is opened per member and closed before each R allocation, as in
 * C_zip_members(). */
SEXP C_zip_read_mem(SEXP zip_)
{
    const void *mem = RAW(zip_);
    size_t mem_size = (size_t) XLENGTH(zip_);
    const char *err = NULL;
    mz_zip_archive zip;
    mz_uint n, i;
    SEXP name, data, crc, method, mtime, ans, nms;

    memset(&zip, 0, sizeof(zip));
    if (!mz_zip_reader_init_mem(&zip, mem, mem_size, 0)) {
        err = zl_last_error(&zip);
        mz_zip_reader_end(&zip);
        Rf_error("zukomplink: %s", err);
    }
    n = mz_zip_reader_get_num_files(&zip);
    mz_zip_reader_end(&zip);
    if (n > ZL_MAX_MEMBERS) {
        Rf_error("zukomplink: archive claims more members than this fixture will read");
    }

    name   = PROTECT(Rf_allocVector(STRSXP,  (R_xlen_t) n));
    data   = PROTECT(Rf_allocVector(VECSXP,  (R_xlen_t) n));
    crc    = PROTECT(Rf_allocVector(REALSXP, (R_xlen_t) n));
    method = PROTECT(Rf_allocVector(INTSXP,  (R_xlen_t) n));
    mtime  = PROTECT(Rf_allocVector(REALSXP, (R_xlen_t) n));

    for (i = 0; i < n; i++) {
        mz_zip_archive_file_stat st;
        SEXP bytes;
        int ok;

        memset(&zip, 0, sizeof(zip));
        ok = mz_zip_reader_init_mem(&zip, mem, mem_size, 0) &&
             mz_zip_reader_file_stat(&zip, i, &st);
        if (!ok) err = zl_last_error(&zip);
        mz_zip_reader_end(&zip);
        if (err == NULL && st.m_uncomp_size > (mz_uint64) ZL_MAX_OUTPUT) {
            err = "member claims to decompress past this fixture's output cap";
        }
        if (err != NULL) {
            UNPROTECT(5);
            Rf_error("zukomplink: %s", err);
        }

        SET_STRING_ELT(name, (R_xlen_t) i, Rf_mkChar(st.m_filename));
        REAL(crc)[i] = (double) st.m_crc32;
        INTEGER(method)[i] = (int) st.m_method;
        REAL(mtime)[i] = (double) st.m_time;
        bytes = Rf_allocVector(RAWSXP, (R_xlen_t) st.m_uncomp_size);
        SET_VECTOR_ELT(data, (R_xlen_t) i, bytes);

        /* extract_to_mem checks the CRC-32 against the central directory
         * and fails on a mismatch, so a success here is a CRC verdict. */
        memset(&zip, 0, sizeof(zip));
        ok = mz_zip_reader_init_mem(&zip, mem, mem_size, 0) &&
             mz_zip_reader_extract_to_mem(&zip, i, RAW(bytes),
                                          (size_t) XLENGTH(bytes), 0);
        if (!ok) err = zl_last_error(&zip);
        mz_zip_reader_end(&zip);
        if (err != NULL) {
            UNPROTECT(5);
            Rf_error("zukomplink: %s", err);
        }
    }

    ans = PROTECT(Rf_allocVector(VECSXP, 5));
    SET_VECTOR_ELT(ans, 0, name);
    SET_VECTOR_ELT(ans, 1, data);
    SET_VECTOR_ELT(ans, 2, crc);
    SET_VECTOR_ELT(ans, 3, method);
    SET_VECTOR_ELT(ans, 4, mtime);
    nms = PROTECT(Rf_allocVector(STRSXP, 5));
    SET_STRING_ELT(nms, 0, Rf_mkChar("name"));
    SET_STRING_ELT(nms, 1, Rf_mkChar("data"));
    SET_STRING_ELT(nms, 2, Rf_mkChar("crc32"));
    SET_STRING_ELT(nms, 3, Rf_mkChar("method"));
    SET_STRING_ELT(nms, 4, Rf_mkChar("mtime"));
    Rf_setAttrib(ans, R_NamesSymbol, nms);
    UNPROTECT(7);
    return ans;
}

SEXP C_miniz_version(void)
{
    /* A call, not MZ_VERSION: the macro would be satisfied by the header
     * alone and would still compile with PKG_LIBS empty. */
    return Rf_mkString(mz_version());
}

/* The codecs through zukomp_static_api() (#173): src/codec_consume.c. */
SEXP C_static_table(void);
SEXP C_static_compress(SEXP bytes, SEXP codec_name, SEXP level);
SEXP C_static_decompress(SEXP bytes, SEXP codec_name, SEXP cap_r,
                         SEXP max_output, SEXP expected);
SEXP C_static_decode_stream(SEXP bytes, SEXP codec_name, SEXP chunk_r,
                            SEXP out_chunk_r, SEXP cap_r, SEXP max_output);

static const R_CallMethodDef call_methods[] = {
    {"C_zip_members",   (DL_FUNC) &C_zip_members,   1},
    {"C_zip_extract",   (DL_FUNC) &C_zip_extract,   3},
    {"C_miniz_version", (DL_FUNC) &C_miniz_version, 0},
    {"C_zip_write",     (DL_FUNC) &C_zip_write,     6},
    {"C_zip_read_mem",  (DL_FUNC) &C_zip_read_mem,  1},
    {"C_static_table",         (DL_FUNC) &C_static_table,         0},
    {"C_static_compress",      (DL_FUNC) &C_static_compress,      3},
    {"C_static_decompress",    (DL_FUNC) &C_static_decompress,    5},
    {"C_static_decode_stream", (DL_FUNC) &C_static_decode_stream, 6},
    {NULL, NULL, 0}
};

void R_init_zukomplink(DllInfo *dll)
{
    R_registerRoutines(dll, NULL, call_methods, NULL, NULL);
    R_useDynamicSymbols(dll, FALSE);
    R_forceSymbols(dll, TRUE);
}
