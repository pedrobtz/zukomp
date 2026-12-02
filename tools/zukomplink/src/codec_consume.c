/* zukomp's codecs through zukomp_static_api() (#173): the table libzukomp.a
 * defines, reached with zukomp.h alone. No zukomp-r.h, no R_GetCCallable, no
 * Imports: -- the shape zugodb's and qio's readers need, where the decoding
 * runs with no R loaded, here wrapped in .Call entry points only so the
 * fixture's tests can drive it.
 *
 * Nothing here holds native memory across an R allocation: each entry point
 * sizes with the table, takes its output buffer from R_alloc (released by
 * R, so an Rf_error cannot leak it), and frees any stream before allocating
 * the result. */

#define R_NO_REMAP
#include <R.h>
#include <Rinternals.h>

#include <stdint.h>
#include <string.h>

#include <zukomp.h>

static const char *zl_status_name(zu_status st)
{
    static const char *names[] = {
        "ZU_OK", "ZU_NEED_INPUT", "ZU_NEED_OUTPUT", "ZU_STREAM_END",
        "ZU_ERR_INVALID_ARGUMENT", "ZU_ERR_UNSUPPORTED", "ZU_ERR_INVALID_DATA",
        "ZU_ERR_TRUNCATED", "ZU_ERR_CHECKSUM", "ZU_ERR_TRAILING",
        "ZU_ERR_MEMORY", "ZU_ERR_OUTPUT_LIMIT", "ZU_ERR_RATIO_LIMIT",
        "ZU_ERR_INTERNAL"
    };
    return ((int) st >= 0 && (size_t) st < sizeof(names) / sizeof(names[0]))
           ? names[st] : "unknown";
}

/* list(status = <zu_status name>, bytes = raw) */
static SEXP zl_result(zu_status st, const uint8_t *p, size_t n)
{
    SEXP out = PROTECT(Rf_allocVector(VECSXP, 2));
    SET_VECTOR_ELT(out, 0, Rf_mkString(zl_status_name(st)));
    SEXP bytes = Rf_allocVector(RAWSXP, (R_xlen_t) n);
    SET_VECTOR_ELT(out, 1, bytes);
    if (n > 0) {
        memcpy(RAW(bytes), p, n);
    }
    SEXP nms = PROTECT(Rf_allocVector(STRSXP, 2));
    SET_STRING_ELT(nms, 0, Rf_mkChar("status"));
    SET_STRING_ELT(nms, 1, Rf_mkChar("bytes"));
    Rf_setAttrib(out, R_NamesSymbol, nms);
    UNPROTECT(2);
    return out;
}

static size_t zl_size(SEXP v)
{
    double d = Rf_asReal(v);
    if (!R_FINITE(d) || d < 0.0 || d > 9007199254740992.0) {
        Rf_error("zukomplink: a size must be a finite non-negative number");
    }
    return (size_t) d;
}

static zu_codec zl_codec(const zukomp_api_v1 *api, SEXP name)
{
    if (!Rf_isString(name) || Rf_xlength(name) != 1 ||
        STRING_ELT(name, 0) == NA_STRING) {
        Rf_error("zukomplink: codec must be a single string");
    }
    return api->codec_lookup(CHAR(STRING_ELT(name, 0)));
}

/* The table's self-description, and what its registry holds:
   list(abi_version, struct_size, codecs = <names, in registry order>,
        register = <status of registering a vtable>). */
SEXP C_static_table(void)
{
    const zukomp_api_v1 *api = zukomp_static_api();
    size_t n = 0;
    zu_status st = api->codec_list(NULL, 0, &n);
    if (st != ZU_OK || n > 64) {
        Rf_error("zukomplink: codec_list failed");
    }
    zu_codec ids[64];
    st = api->codec_list(ids, 64, &n);
    if (st != ZU_OK) {
        Rf_error("zukomplink: codec_list failed");
    }

    /* A well-formed vtable for a vendor-range id: the shared object's
       registry would accept it, the static table must refuse it. */
    zu_codec_vtable v;
    memset(&v, 0, sizeof(v));
    v.struct_size = (uint32_t) sizeof(v);
    v.codec = (uint32_t) ZU_CODEC_VENDOR_BASE + 7u;
    v.name = "zukomplink-probe";
    v.source = "zukomplink";
    zu_status reg = api->register_codec(&v);

    SEXP out = PROTECT(Rf_allocVector(VECSXP, 4));
    SET_VECTOR_ELT(out, 0, Rf_ScalarInteger((int) api->abi_version));
    SET_VECTOR_ELT(out, 1, Rf_ScalarInteger((int) api->struct_size));
    SEXP codecs = Rf_allocVector(STRSXP, (R_xlen_t) n);
    SET_VECTOR_ELT(out, 2, codecs);
    for (size_t i = 0; i < n; i++) {
        zu_codec_info info;
        memset(&info, 0, sizeof(info));
        info.struct_size = (uint32_t) sizeof(info);
        if (api->codec_get_info(ids[i], &info) != ZU_OK) {
            UNPROTECT(1);
            Rf_error("zukomplink: codec_get_info failed for a listed codec");
        }
        SET_STRING_ELT(codecs, (R_xlen_t) i, Rf_mkChar(info.name));
    }
    SET_VECTOR_ELT(out, 3, Rf_mkString(zl_status_name(reg)));
    SEXP nms = PROTECT(Rf_allocVector(STRSXP, 4));
    SET_STRING_ELT(nms, 0, Rf_mkChar("abi_version"));
    SET_STRING_ELT(nms, 1, Rf_mkChar("struct_size"));
    SET_STRING_ELT(nms, 2, Rf_mkChar("codecs"));
    SET_STRING_ELT(nms, 3, Rf_mkChar("register"));
    Rf_setAttrib(out, R_NamesSymbol, nms);
    UNPROTECT(2);
    return out;
}

/* One-shot compression, the buffer sized by compress_bound. NULL level is
   ZU_LEVEL_DEFAULT. */
SEXP C_static_compress(SEXP bytes, SEXP codec_name, SEXP level)
{
    const zukomp_api_v1 *api = zukomp_static_api();
    zu_encoder_opts opts;
    memset(&opts, 0, sizeof(opts));
    opts.struct_size = (uint32_t) sizeof(opts);
    opts.codec = zl_codec(api, codec_name);
    opts.level = Rf_isNull(level) ? ZU_LEVEL_DEFAULT
                                  : (int32_t) Rf_asInteger(level);
    size_t n = (size_t) Rf_xlength(bytes);
    size_t cap = 0;
    zu_status st = api->compress_bound(opts.codec, opts.level, n, &cap);
    if (st != ZU_OK) {
        return zl_result(st, NULL, 0);
    }
    uint8_t *dst = (uint8_t *) R_alloc(cap > 0 ? cap : 1, 1);
    size_t written = 0;
    st = api->compress_one(&opts, RAW(bytes), n, dst, cap, &written);
    return zl_result(st, dst, written);
}

/* One-shot decompression into `cap` bytes, as a container reader does with
   the length it recorded: max_output enforced, `expected` (if not NULL)
   passed as ZU_DEC_EXPECTED_SIZE, trailing bytes refused, members
   concatenated. */
SEXP C_static_decompress(SEXP bytes, SEXP codec_name, SEXP cap_r,
                         SEXP max_output, SEXP expected)
{
    const zukomp_api_v1 *api = zukomp_static_api();
    zu_decoder_opts opts;
    memset(&opts, 0, sizeof(opts));
    opts.struct_size = (uint32_t) sizeof(opts);
    opts.codec = zl_codec(api, codec_name);
    opts.max_output = (uint64_t) zl_size(max_output);
    opts.flags = ZU_DEC_REJECT_TRAILING | ZU_DEC_CONCAT_MEMBERS;
    if (!Rf_isNull(expected)) {
        opts.flags |= ZU_DEC_EXPECTED_SIZE;
        opts.expected_size = (uint64_t) zl_size(expected);
    }
    size_t cap = zl_size(cap_r);
    uint8_t *dst = (uint8_t *) R_alloc(cap > 0 ? cap : 1, 1);
    size_t written = 0;
    zu_status st = api->decompress_one(&opts, RAW(bytes),
                                       (size_t) Rf_xlength(bytes),
                                       dst, cap, &written);
    return zl_result(st, dst, written);
}

/* Streaming decode, `chunk` input bytes per call, into a buffer of `cap`
   bytes handed over `out_chunk` bytes at a time: the decoder sees every
   split of input and output the chunk sizes make. Same option flags as
   C_static_decompress, without EXPECTED_SIZE. */
SEXP C_static_decode_stream(SEXP bytes, SEXP codec_name, SEXP chunk_r,
                            SEXP out_chunk_r, SEXP cap_r, SEXP max_output)
{
    const zukomp_api_v1 *api = zukomp_static_api();
    zu_decoder_opts opts;
    memset(&opts, 0, sizeof(opts));
    opts.struct_size = (uint32_t) sizeof(opts);
    opts.codec = zl_codec(api, codec_name);
    opts.max_output = (uint64_t) zl_size(max_output);
    opts.flags = ZU_DEC_REJECT_TRAILING | ZU_DEC_CONCAT_MEMBERS;

    size_t chunk = zl_size(chunk_r), out_chunk = zl_size(out_chunk_r);
    size_t cap = zl_size(cap_r);
    if (chunk == 0 || out_chunk == 0) {
        Rf_error("zukomplink: chunk sizes must be positive");
    }
    uint8_t *dst = (uint8_t *) R_alloc(cap > 0 ? cap : 1, 1);
    const uint8_t *src = RAW(bytes);
    const size_t n = (size_t) Rf_xlength(bytes);

    zu_decoder *d = NULL;
    zu_status st = api->decoder_new(&d, &opts);
    if (st != ZU_OK) {
        return zl_result(st, NULL, 0);
    }
    zu_buffer buf;
    memset(&buf, 0, sizeof(buf));
    buf.dst = dst;
    for (;;) {
        const size_t fed = buf.src_pos, got = buf.dst_pos;
        buf.src = src;
        buf.src_size = (n - fed > chunk) ? fed + chunk : n;
        buf.dst_size = (cap - got > out_chunk) ? got + out_chunk : cap;
        zu_flush fl = (buf.src_size == n) ? ZU_FINISH : ZU_RUN;
        st = api->decoder_process(d, &buf, fl);
        if (st == ZU_STREAM_END || (int) st >= (int) ZU_ERR_INVALID_ARGUMENT) {
            break;
        }
        /* NEED_INPUT, NEED_OUTPUT or OK: go round with more of whichever
           is wanted -- unless this call moved nothing and there is no more
           of either to offer, which is where a caller gives up too. */
        if (buf.src_pos == fed && buf.dst_pos == got &&
            buf.src_size == n && buf.dst_size == cap) {
            break;
        }
    }
    size_t written = buf.dst_pos;
    api->decoder_free(d);
    return zl_result(st, dst, written);
}
