#include <R.h>
#include <Rinternals.h>
#include <R_ext/Rdynload.h>
#include <R_ext/Visibility.h>

#include "zukomp-r.h"
#include "zu_internal.h"
#include "zuarchive.h"

SEXP zukomp_vendored(void);
SEXP zukomp_all_status_strings(void);
SEXP zukomp_abi_version(void);
SEXP zukomp_codec_table(void);
SEXP zukomp_codec_available(SEXP name);
SEXP zukomp_status_codes(void);
SEXP zukomp_test_stream(SEXP bytes, SEXP codec, SEXP encode, SEXP in_chunk,
                        SEXP out_chunk, SEXP max_output, SEXP max_ratio,
                        SEXP flush_every, SEXP level,
                        SEXP reject_trailing, SEXP concat_members,
                        SEXP expected_size);
SEXP zukomp_test_grow(SEXP near_size_max);
SEXP zukomp_test_grow_edge(SEXP headroom, SEXP needed);
SEXP zukomp_test_encoder_reset(SEXP bytes, SEXP codec, SEXP level1, SEXP level2);
SEXP zukomp_test_decompress_one(SEXP bytes, SEXP codec, SEXP cap,
                                SEXP expected_size);
SEXP zukomp_registry_generation(void);
SEXP zukomp_test_compress_one(SEXP bytes, SEXP codec, SEXP level, SEXP delta);
SEXP zukomp_test_compress_bound(SEXP codec, SEXP level, SEXP n);
SEXP zukomp_test_lz4b_ceilings(SEXP encode_in, SEXP decode_in);
SEXP zukomp_test_deflate_slice(SEXP slice);
SEXP zukomp_test_decoder_reset(SEXP a, SEXP b, SEXP codec, SEXP max_output);
SEXP zukomp_test_decoder_reset_codec(SEXP from, SEXP to);
SEXP zukomp_test_vtable_levels(SEXP kase);
SEXP zukomp_test_outbuf_live(void);
SEXP zukomp_test_stream_live(void);
SEXP zukomp_test_sequence(SEXP input, SEXP codec, SEXP encode, SEXP ops,
                          SEXP max_output, SEXP max_ratio, SEXP flags,
                          SEXP expected_size, SEXP level);
SEXP zukomp_test_info_short(SEXP codec, SEXP shrt);
SEXP zukomp_compress(SEXP bytes, SEXP codec, SEXP level);
SEXP zukomp_decompress(SEXP bytes, SEXP codec, SEXP max_output, SEXP max_ratio);
SEXP zukomp_build_info(void);
SEXP zukomp_detect(SEXP bytes);
SEXP zukomp_api_struct_size(void);
SEXP zukomp_get_api_r(SEXP requested);
SEXP zukomp_test_api_table_identity(void);
const zukomp_api_v1 *zukomp_get_api(uint32_t requested);

/* The archive layer's .Call entry points, in src/zuarchive.c (#208, from
   zuarchive). Registered as C_zuarchive_*: the names R/archive.R and its
   siblings call them by, which zuarchive's useDynLib(.fixes = "C_") gave
   them. A namespace takes one .fixes per DLL, and zukomp's R code calls its
   own entry points unprefixed, so the prefix is in the registered name. */
SEXP zuarchive_regular(SEXP paths);
SEXP zuarchive_parent_dirs(SEXP x, SEXP paths);
SEXP zuarchive_test_tick(SEXP n);
SEXP zuarchive_path_clean(SEXP names, SEXP windows);
SEXP zuarchive_zip_write(SEXP path, SEXP names, SEXP files, SEXP sizes, SEXP mtimes, SEXP deflate);
SEXP zuarchive_extract(SEXP handle, SEXP root, SEXP index, SEXP names, SEXP rels, SEXP kinds, SEXP sources, SEXP targets);
SEXP zuarchive_link_resolve(SEXP members, SEXP targets, SEXP windows);
SEXP zuarchive_tar_write(SEXP path, SEXP names, SEXP files, SEXP sizes, SEXP mtimes);
SEXP zuarchive_zip_list(SEXP handle);
SEXP zuarchive_zip_read(SEXP handle, SEXP name);
SEXP zuarchive_zip_stream(SEXP handle, SEXP name, SEXP callback, SEXP chunk, SEXP rho);
SEXP zuarchive_detect(SEXP x);
SEXP zuarchive_open(SEXP src, SEXP format, SEXP sniffed, SEXP limits);
SEXP zuarchive_handle_check(SEXP x);
SEXP zuarchive_handle_info(SEXP x);
SEXP zuarchive_handle_release(SEXP x);
SEXP zuarchive_codes(void);
SEXP zuarchive_miniz_version(void);
SEXP zuarchive_capi_table(void);
SEXP zuarchive_capi_read(SEXP src, SEXP name, SEXP mode, SEXP chunk, SEXP limits);

/* zuarchive_get_api(), the archive layer's table (src/zuar/zuar_api.c). */
const zuarchive_api_v1 *zuarchive_get_api(uint32_t requested);

static const R_CallMethodDef call_methods[] = {
    {"zukomp_vendored",           (DL_FUNC) &zukomp_vendored,           0},
    {"zukomp_all_status_strings", (DL_FUNC) &zukomp_all_status_strings, 0},
    {"zukomp_abi_version",        (DL_FUNC) &zukomp_abi_version,        0},
    {"zukomp_codec_table",        (DL_FUNC) &zukomp_codec_table,        0},
    {"zukomp_codec_available",    (DL_FUNC) &zukomp_codec_available,    1},
    {"zukomp_status_codes",       (DL_FUNC) &zukomp_status_codes,       0},
    {"zukomp_test_stream",        (DL_FUNC) &zukomp_test_stream,       12},
    {"zukomp_test_grow",          (DL_FUNC) &zukomp_test_grow,          1},
    {"zukomp_test_grow_edge",     (DL_FUNC) &zukomp_test_grow_edge,     2},
    {"zukomp_test_encoder_reset", (DL_FUNC) &zukomp_test_encoder_reset,  4},
    {"zukomp_test_decompress_one",(DL_FUNC) &zukomp_test_decompress_one, 4},
    {"zukomp_registry_generation",(DL_FUNC) &zukomp_registry_generation, 0},
    {"zukomp_test_compress_one",  (DL_FUNC) &zukomp_test_compress_one,  4},
    {"zukomp_test_compress_bound",(DL_FUNC) &zukomp_test_compress_bound, 3},
    {"zukomp_test_lz4b_ceilings", (DL_FUNC) &zukomp_test_lz4b_ceilings,  2},
    {"zukomp_test_deflate_slice", (DL_FUNC) &zukomp_test_deflate_slice,  1},
    {"zukomp_test_decoder_reset", (DL_FUNC) &zukomp_test_decoder_reset,  4},
    {"zukomp_test_decoder_reset_codec",
                          (DL_FUNC) &zukomp_test_decoder_reset_codec,    2},
    {"zukomp_test_vtable_levels", (DL_FUNC) &zukomp_test_vtable_levels,  1},
    {"zukomp_test_outbuf_live",   (DL_FUNC) &zukomp_test_outbuf_live,    0},
    {"zukomp_test_stream_live",   (DL_FUNC) &zukomp_test_stream_live,    0},
    {"zukomp_test_sequence",      (DL_FUNC) &zukomp_test_sequence,       9},
    {"zukomp_test_info_short",    (DL_FUNC) &zukomp_test_info_short,     2},
    {"zukomp_compress",           (DL_FUNC) &zukomp_compress,           3},
    {"zukomp_decompress",         (DL_FUNC) &zukomp_decompress,         4},
    {"zukomp_build_info",         (DL_FUNC) &zukomp_build_info,         0},
    {"zukomp_detect",             (DL_FUNC) &zukomp_detect,             1},
    {"zukomp_api_struct_size",    (DL_FUNC) &zukomp_api_struct_size,    0},
    {"zukomp_get_api_r",          (DL_FUNC) &zukomp_get_api_r,          1},
    {"zukomp_test_api_table_identity", (DL_FUNC) &zukomp_test_api_table_identity, 0},
    {"C_zuarchive_regular", (DL_FUNC) &zuarchive_regular, 1},
    {"C_zuarchive_parent_dirs", (DL_FUNC) &zuarchive_parent_dirs, 2},
    {"C_zuarchive_test_tick", (DL_FUNC) &zuarchive_test_tick, 1},
    {"C_zuarchive_path_clean", (DL_FUNC) &zuarchive_path_clean, 2},
    {"C_zuarchive_zip_write", (DL_FUNC) &zuarchive_zip_write, 6},
    {"C_zuarchive_extract", (DL_FUNC) &zuarchive_extract, 8},
    {"C_zuarchive_link_resolve", (DL_FUNC) &zuarchive_link_resolve, 3},
    {"C_zuarchive_tar_write", (DL_FUNC) &zuarchive_tar_write, 5},
    {"C_zuarchive_zip_list", (DL_FUNC) &zuarchive_zip_list, 1},
    {"C_zuarchive_zip_read", (DL_FUNC) &zuarchive_zip_read, 2},
    {"C_zuarchive_zip_stream", (DL_FUNC) &zuarchive_zip_stream, 5},
    {"C_zuarchive_detect", (DL_FUNC) &zuarchive_detect, 1},
    {"C_zuarchive_open", (DL_FUNC) &zuarchive_open, 4},
    {"C_zuarchive_handle_check", (DL_FUNC) &zuarchive_handle_check, 1},
    {"C_zuarchive_handle_info", (DL_FUNC) &zuarchive_handle_info, 1},
    {"C_zuarchive_handle_release", (DL_FUNC) &zuarchive_handle_release, 1},
    {"C_zuarchive_codes", (DL_FUNC) &zuarchive_codes, 0},
    {"C_zuarchive_miniz_version", (DL_FUNC) &zuarchive_miniz_version, 0},
    {"C_zuarchive_capi_table", (DL_FUNC) &zuarchive_capi_table, 0},
    {"C_zuarchive_capi_read", (DL_FUNC) &zuarchive_capi_read, 5},
    {NULL, NULL, 0}
};

void attribute_visible R_init_zukomp(DllInfo *dll)
{
    R_registerRoutines(dll, NULL, call_methods, NULL, NULL);
    R_useDynamicSymbols(dll, FALSE);
    R_forceSymbols(dll, TRUE);

    /* The only point at which the registry is written. Doing it here, before
       any encoder or decoder can exist, is what makes the registry read-only
       for the rest of the session and the rest of zukomp thread-safe.
       Failure here is a programming error in this package, not anything a
       user can provoke, so refusing to load is the right response. */
    if (zu_int_register_builtin_codecs() != ZU_OK) {
        Rf_error("zukomp: failed to register built-in codecs");
    }

    /* The single entry point downstream packages resolve. Registered after
       the codecs, so a consumer that reaches the table can rely on the
       registry already being populated. */
    R_RegisterCCallable("zukomp", "zukomp_get_api", (DL_FUNC) zukomp_get_api);
    /* The archive layer's table (inst/include/zuarchive-r.h, #208): under
       zukomp's name now, as the callable zuarchive registered for itself.
       By address, so nothing more is exported. */
    R_RegisterCCallable("zukomp", "zuarchive_get_api",
                        (DL_FUNC) zuarchive_get_api);
}
