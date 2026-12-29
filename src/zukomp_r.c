/* R-visible entry points. Everything here is glue: it converts between SEXP
   and the pure-C ABI in zukomp.h and raises no condition of its own beyond
   argument validation. Entry points are prefixed zukomp_ per design 14. */
#include <R.h>
#include <Rinternals.h>

#include "miniz.h"
#include "zstd.h"
#include "lz4.h"
#include "zu_rglue.h"

/* Walks 0..ZU_ERR_INTERNAL and returns zu_status_string() for each, so the
   test suite can assert that every enumerator has a real description
   without hardcoding the list on the R side. */
SEXP zukomp_all_status_strings(void)
{
    const int n = (int) ZU_ERR_INTERNAL + 1;
    SEXP out = PROTECT(Rf_allocVector(STRSXP, n));
    for (int i = 0; i < n; i++) {
        SET_STRING_ELT(out, i, Rf_mkChar(zu_status_string((zu_status) i)));
    }
    UNPROTECT(1);
    return out;
}

SEXP zukomp_abi_version(void)
{
    return Rf_ScalarInteger((int) zu_abi_version());
}

/* -- registry projection ------------------------------------------------- */

static SEXP zu_int_str_or_na(const char *s)
{
    return (s == NULL) ? NA_STRING : Rf_mkChar(s);
}

/* Resolves a length-1 character codec name to its identity, or ZU_CODEC_NONE.
   Raising the condition is R's job, so this only reports. */
static zu_codec zu_int_codec_from_sexp(SEXP name)
{
    if (TYPEOF(name) != STRSXP || Rf_xlength(name) != 1 ||
        STRING_ELT(name, 0) == NA_STRING) {
        return ZU_CODEC_NONE;
    }
    return zu_codec_lookup(CHAR(STRING_ELT(name, 0)));
}

SEXP zukomp_codec_available(SEXP name)
{
    zu_codec codec = zu_int_codec_from_sexp(name);
    if (codec == ZU_CODEC_NONE) {
        return Rf_ScalarLogical(NA_LOGICAL);   /* name unknown to this build */
    }
    return Rf_ScalarLogical(zu_codec_available(codec) ? TRUE : FALSE);
}

/* The registry's mutation counter, which is what the R codec-table cache
   keys on. Returned as a double: it is a uint64_t, and R has no integer
   type that holds one. */
SEXP zukomp_registry_generation(void)
{
    return Rf_ScalarReal((double) zu_int_registry_generation());
}

/* Every codec this build knows the name of, followed by any third-party
   registrations, as parallel vectors for komp_codecs() to make a data frame
   from. Building the frame in R keeps this function free of attribute
   fiddling; building the *columns* in C keeps the registry the single
   source of truth. */
SEXP zukomp_codec_table(void)
{
    const size_t n_declared = zu_int_declared_count();
    const size_t n_reg      = zu_int_registry_count();

    /* Third-party codecs are absent from the declared table, so count them
       separately rather than assuming registered implies declared.
     *
     * NOTE: n_extra is necessarily 0 until a satellite package registers a
     * codec, so this branch and the row-selection loop below are not
     * exercised by the current suite. Stage 12's consumer package is what
     * first proves them; registration is deliberately C-only and
     * init-time-only, so there is no way to reach it from R without
     * breaking the read-only-after-init invariant that lets the test suite
     * run in parallel. Treat this path as unverified until then. */
    size_t n_extra = 0;
    for (size_t i = 0; i < n_reg; i++) {
        const zu_codec_vtable *v = zu_int_registry_at(i);
        if (zu_int_declared_for((zu_codec) v->codec) == NULL) {
            n_extra++;
        }
    }

    const R_xlen_t n = (R_xlen_t) (n_declared + n_extra);
    const int n_col = 13;

    SEXP out = PROTECT(Rf_allocVector(VECSXP, n_col));

    SEXP id       = Rf_allocVector(STRSXP, n); SET_VECTOR_ELT(out, 0, id);
    SEXP avail    = Rf_allocVector(LGLSXP, n); SET_VECTOR_ELT(out, 1, avail);
    SEXP can_enc  = Rf_allocVector(LGLSXP, n); SET_VECTOR_ELT(out, 2, can_enc);
    SEXP can_dec  = Rf_allocVector(LGLSXP, n); SET_VECTOR_ELT(out, 3, can_dec);
    SEXP lvl_min  = Rf_allocVector(INTSXP, n); SET_VECTOR_ELT(out, 4, lvl_min);
    SEXP lvl_max  = Rf_allocVector(INTSXP, n); SET_VECTOR_ELT(out, 5, lvl_max);
    SEXP lvl_def  = Rf_allocVector(INTSXP, n); SET_VECTOR_ELT(out, 6, lvl_def);
    SEXP lvl_fast = Rf_allocVector(INTSXP, n); SET_VECTOR_ELT(out, 7, lvl_fast);
    SEXP lvl_best = Rf_allocVector(INTSXP, n); SET_VECTOR_ELT(out, 8, lvl_best);
    SEXP detect   = Rf_allocVector(LGLSXP, n); SET_VECTOR_ELT(out, 9, detect);
    SEXP can_flu  = Rf_allocVector(LGLSXP, n); SET_VECTOR_ELT(out, 10, can_flu);
    SEXP ce       = Rf_allocVector(STRSXP, n); SET_VECTOR_ELT(out, 11, ce);
    SEXP source   = Rf_allocVector(STRSXP, n); SET_VECTOR_ELT(out, 12, source);

    for (R_xlen_t row = 0; row < n; row++) {
        const zu_int_codec_decl *decl = NULL;
        const zu_codec_vtable   *v    = NULL;

        if ((size_t) row < n_declared) {
            decl = zu_int_declared_at((size_t) row);
            v    = zu_int_registry_lookup(decl->codec);
        } else {
            /* walk the registry again for the row-th undeclared codec */
            size_t want = (size_t) row - n_declared, seen = 0;
            for (size_t i = 0; i < n_reg; i++) {
                const zu_codec_vtable *cand = zu_int_registry_at(i);
                if (zu_int_declared_for((zu_codec) cand->codec) != NULL) {
                    continue;
                }
                if (seen++ == want) { v = cand; break; }
            }
        }

        if (v == NULL && decl == NULL) {
            /* The rows were counted above, by a second pass over the same
               registry; reaching here means the two counts disagree. Only
               R objects are held, so raising is safe (#99). */
            Rf_error("zukomp internal error: codec table row %ld has no codec",
                     (long) row);
        }
        const char *name = (v != NULL) ? v->name : decl->name;
        SET_STRING_ELT(id, row, Rf_mkChar(name));
        LOGICAL(avail)[row] = (v != NULL) ? TRUE : FALSE;

        if (v == NULL) {
            /* Name known, implementation absent: everything capability-shaped
               is genuinely unknown, so NA rather than a misleading FALSE. */
            LOGICAL(can_enc)[row] = NA_LOGICAL;
            LOGICAL(can_dec)[row] = NA_LOGICAL;
            LOGICAL(detect)[row]  = NA_LOGICAL;
            LOGICAL(can_flu)[row] = NA_LOGICAL;
            INTEGER(lvl_min)[row] = NA_INTEGER;
            INTEGER(lvl_max)[row] = NA_INTEGER;
            INTEGER(lvl_def)[row] = NA_INTEGER;
            INTEGER(lvl_fast)[row] = NA_INTEGER;
            INTEGER(lvl_best)[row] = NA_INTEGER;
            SET_STRING_ELT(ce, row, zu_int_str_or_na(decl->content_encoding));
            SET_STRING_ELT(source, row, NA_STRING);
            continue;
        }

        LOGICAL(can_enc)[row] = (v->flags & ZU_CAN_ENCODE) ? TRUE : FALSE;
        LOGICAL(can_dec)[row] = (v->flags & ZU_CAN_DECODE) ? TRUE : FALSE;
        LOGICAL(detect)[row]  = (v->magic != NULL || v->sniff != NULL)
                                ? TRUE : FALSE;
        /* ZU_CAN_FLUSH is what zu_encoder_process() checks before letting a
           ZU_FLUSH through, so publishing it here is the difference between
           a caller discovering flush support and a caller finding out by
           getting ZU_ERR_UNSUPPORTED mid-body. */
        LOGICAL(can_flu)[row] = (v->flags & ZU_CAN_FLUSH) ? TRUE : FALSE;

        /* All three zero is the header's encoding of "this codec has no
           level axis" (identity, and later snappy). Report NA rather than a
           0..0 range that invites callers to pass level = 0. */
        int has_levels = !(v->level_min == 0 && v->level_max == 0 &&
                           v->level_default == 0);
        INTEGER(lvl_min)[row] = has_levels ? v->level_min : NA_INTEGER;
        INTEGER(lvl_max)[row] = has_levels ? v->level_max : NA_INTEGER;
        INTEGER(lvl_def)[row] = has_levels ? v->level_default : NA_INTEGER;

        /* Where the abstract names land. Asked of the vtable rather than
           derived from the range: level_min is stored blocks for DEFLATE and
           the *fast* end for LZ4's inverted acceleration factor, so only the
           codec can answer. NA alongside the rest when there is no level
           axis -- all three names then resolve to the codec's default. */
        INTEGER(lvl_fast)[row] = has_levels ? zu_int_vtable_level_fast(v)
                                            : NA_INTEGER;
        INTEGER(lvl_best)[row] = has_levels ? zu_int_vtable_level_best(v)
                                            : NA_INTEGER;

        SET_STRING_ELT(ce, row, zu_int_str_or_na(v->content_encoding));
        SET_STRING_ELT(source, row, zu_int_str_or_na(v->source));
    }

    UNPROTECT(1);
    return out;
}

/* -- whole-buffer entry points ------------------------------------------- */

/* NA_INTEGER and ZU_LEVEL_DEFAULT are both INT_MIN, so an R level that
   failed to narrow is indistinguishable from "use the codec's default"
   unless NULL and NA are told apart *before* the value is read. Silently
   honouring an unrepresentable level as the default is worse than
   refusing it: the caller believes they asked for level 9.

   Returns 0 on success, non-zero if the level is present but not
   representable. */
int zu_int_level_from_sexp(SEXP r_level, int32_t *out)
{
    *out = ZU_LEVEL_DEFAULT;
    if (Rf_isNull(r_level) || Rf_xlength(r_level) == 0) {
        return 0;
    }
    int lv = Rf_asInteger(r_level);
    if (lv == NA_INTEGER) {
        return 1;
    }
    *out = (int32_t) lv;
    return 0;
}

/* Casting a non-finite or out-of-range double to an integer type is
   undefined behaviour (C11 6.3.1.4), which UBSan flags as
   float-cast-overflow. R validates these too; this is the backstop for the
   test harness and for any future caller that forgets. */
int zu_int_u64_from_real(double v, uint64_t *out)
{
    *out = 0;
    if (!R_FINITE(v) || v < 0.0 || v > 9007199254740992.0 /* 2^53 */) {
        return 1;
    }
    /* Refuse a fractional value rather than truncating it. R rejects these
       first and produces the user-facing condition, but this boundary must
       not quietly accept one from a future or test caller: truncation turns
       a limit in (0, 1) into 0, which is the "no limit" sentinel, so the
       silent failure mode is a disabled guard rather than a wrong number. */
    uint64_t narrowed = (uint64_t) v;
    if ((double) narrowed != v) {
        return 1;
    }
    *out = narrowed;
    return 0;
}

int zu_int_u32_from_int(int v, uint32_t *out)
{
    *out = 0;
    if (v == NA_INTEGER || v < 0) {
        return 1;
    }
    *out = (uint32_t) v;
    return 0;
}

/* Chunk sizes take the same treatment as the limits: NA, Inf and a negative
   value all cast to something enormous rather than failing, and a wrapped
   size_t then drives the growth arithmetic. */
int zu_int_size_from_real(double v, size_t *out)
{
    *out = 0;
    if (!R_FINITE(v) || v < 0.0 || v > 9007199254740992.0 /* 2^53 */) {
        return 1;
    }
    if (v > (double) SIZE_MAX) {
        return 1;
    }
    *out = (size_t) v;
    return 0;
}


/* Both of these return a (status, bytes) pair and let R raise the
   condition: design 13 rule 1 forbids Rf_error() from anywhere that holds
   heap state, and zu_int_run_whole() holds stream handles. */
static SEXP zu_int_whole(SEXP r_bytes, int encode, SEXP r_codec, SEXP r_level,
                         double max_output, int max_ratio, uint32_t dec_flags)
{
    zu_int_run_opts r;
    memset(&r, 0, sizeof(r));
    r.src    = (const uint8_t *) RAW(r_bytes);
    r.n      = (size_t) Rf_xlength(r_bytes);
    r.encode = encode;
    r.codec  = zu_codec_lookup(CHAR(STRING_ELT(r_codec, 0)));
    r.dec_flags = dec_flags;

    if (zu_int_level_from_sexp(r_level, &r.level) != 0 ||
        zu_int_u64_from_real(max_output, &r.max_output) != 0 ||
        zu_int_u32_from_int(max_ratio, &r.max_ratio) != 0) {
        return zu_int_result(ZU_ERR_INVALID_ARGUMENT, NULL, 0);
    }

    /* 64 KiB output chunks: large enough that the per-call overhead
       disappears, small enough that a limit stops a bomb promptly. Input is
       offered in 64 KiB chunks too when decoding, for the same reason.
     *
       When encoding, the whole input goes in one call, with ZU_FINISH. It
       is already in memory, so this costs nothing, and it is the one shape
       in which a codec knows the total size before it starts: zstd and
       lz4-frame then record it in the frame header, and zstd sizes its
       tables to it, which at high levels is the difference between a few
       kilobytes and hundreds of megabytes for a small input. The *decoded*
       result never depends on chunking -- the sweeps prove that -- but
       those two codecs' encoded bytes do, so komp_compress() fixes the one
       chunking that gives every caller the same, best, output. */
    r.in_chunk  = encode ? ((r.n > 0) ? r.n : 1u) : 64u * 1024u;
    r.out_chunk = 64u * 1024u;

    if (r.codec == ZU_CODEC_NONE) {
        return zu_int_result(ZU_ERR_UNSUPPORTED, NULL, 0);
    }

    zu_int_outbuf out;
    memset(&out, 0, sizeof(out));
    /* The sink is malloc'd and owned by this external pointer for as long
       as out.buf is read, so an interrupt inside the drive loop frees it
       instead of leaking it. */
    SEXP owner = PROTECT(zu_int_outbuf_owner(&out));

    zu_status st = zu_int_run_whole(&r, &out);

    /* A failed stream's output is not a valid prefix of anything (design 9,
       rule 1), and R reads only its length, for the condition's
       output_bytes. Copying it anyway put a second copy of up to
       max_output bytes -- 1 GiB by default -- in R's heap beside the sink,
       so a bomb stopped at the cap peaked at twice the cap, and a host
       that could not spare the second copy raised R's "cannot allocate
       vector" in place of zukomp_output_limit. */
    const int ok = (st == ZU_OK || st == ZU_STREAM_END);
    SEXP result = PROTECT(ok ? zu_int_result(st, out.buf, out.used)
                             : zu_int_result_count(st, out.used));
    zu_int_outbuf_release(&out);
    UNPROTECT(2);
    (void) owner;
    return result;
}

SEXP zukomp_compress(SEXP bytes, SEXP codec, SEXP level)
{
    return zu_int_whole(bytes, 1, codec, level, 0, 0, 0);
}

SEXP zukomp_decompress(SEXP bytes, SEXP codec, SEXP max_output, SEXP max_ratio)
{
    return zu_int_whole(bytes, 0, codec, R_NilValue,
                        Rf_asReal(max_output), Rf_asInteger(max_ratio),
                        ZU_DEC_REJECT_TRAILING | ZU_DEC_CONCAT_MEMBERS);
}

/* Provenance for komp_info(): what was vendored, and the trim applied to
   it. Reported from C rather than read from the manifest at runtime,
   because tools/ is not installed and what matters is what was actually
   compiled in. */
/* Provenance of the vendored sources, read from the compiled-in headers
   rather than from tools/vendor/manifest.tsv -- the manifest is not
   installed, and what matters here is what was actually built. Named vector,
   one entry per vendored source. */
/* carquet, which supplies the Snappy codec, has no version macro: this is
   the release tools/vendor/manifest.tsv pins, and tools/vendor/verify fails
   if the two disagree. */
#define ZU_INT_SNAPPY_VERSION "0.9.0"

SEXP zukomp_vendored(void)
{
    /* The compiled-in macros, not the libraries' run-time version calls:
       this is what the build was made from, and test-abi.R compares it to
       the literal tools/vendor/verify keeps in step with the manifest. */
    SEXP out = PROTECT(Rf_allocVector(STRSXP, 4));
    SET_STRING_ELT(out, 0, Rf_mkChar(MZ_VERSION));
    SET_STRING_ELT(out, 1, Rf_mkChar(ZSTD_VERSION_STRING));
    SET_STRING_ELT(out, 2, Rf_mkChar(LZ4_VERSION_STRING));
    SET_STRING_ELT(out, 3, Rf_mkChar(ZU_INT_SNAPPY_VERSION));
    SEXP nms = PROTECT(Rf_allocVector(STRSXP, 4));
    SET_STRING_ELT(nms, 0, Rf_mkChar("miniz"));
    SET_STRING_ELT(nms, 1, Rf_mkChar("zstd"));
    SET_STRING_ELT(nms, 2, Rf_mkChar("lz4"));
    SET_STRING_ELT(nms, 3, Rf_mkChar("snappy"));
    Rf_setAttrib(out, R_NamesSymbol, nms);
    UNPROTECT(2);
    return out;
}

/* The defines the linked miniz was compiled with. src/Makevars compiles this
   file under MINIZ_ZIP_CPPFLAGS, as it does vendor/miniz/miniz_zip.o, so
   since #208 the four the ZIP layer undoes are absent and MINIZ_NO_CLOCK is
   present: the codecs' own, trimmed view of miniz.h is not what was linked. */
SEXP zukomp_build_info(void)
{
    static const char *defines[] = {
#ifdef MINIZ_NO_ARCHIVE_APIS
        "MINIZ_NO_ARCHIVE_APIS",
#endif
#ifdef MINIZ_NO_ARCHIVE_WRITING_APIS
        "MINIZ_NO_ARCHIVE_WRITING_APIS",
#endif
#ifdef MINIZ_NO_STDIO
        "MINIZ_NO_STDIO",
#endif
#ifdef MINIZ_NO_TIME
        "MINIZ_NO_TIME",
#endif
#ifdef MINIZ_NO_ZLIB_COMPATIBLE_NAMES
        "MINIZ_NO_ZLIB_COMPATIBLE_NAMES",
#endif
#ifdef MINIZ_NO_PNG_APIS
        "MINIZ_NO_PNG_APIS",
#endif
#ifdef MINIZ_NO_ASSERT
        "MINIZ_NO_ASSERT",
#endif
#ifdef MINIZ_NO_CLOCK
        "MINIZ_NO_CLOCK",
#endif
#if defined(ZSTD_DISABLE_ASM) && ZSTD_DISABLE_ASM
        "ZSTD_DISABLE_ASM",
#endif
#if defined(ZSTD_LEGACY_SUPPORT) && ZSTD_LEGACY_SUPPORT == 0
        "ZSTD_LEGACY_SUPPORT=0",
#endif
        NULL
    };
    int n = 0;
    while (defines[n] != NULL) { n++; }

    SEXP out = PROTECT(Rf_allocVector(STRSXP, n));
    for (int i = 0; i < n; i++) {
        SET_STRING_ELT(out, i, Rf_mkChar(defines[i]));
    }
    UNPROTECT(1);
    return out;
}

/* Returns the detected codec's name, or NA when nothing matched. Refusing
   to guess is a result, not an error, so this reports rather than raises;
   komp_decompress() turns NA into a condition. */
SEXP zukomp_detect(SEXP bytes)
{
    zu_codec codec = ZU_CODEC_NONE;
    zu_status st = zu_sniff((const uint8_t *) RAW(bytes),
                            (size_t) Rf_xlength(bytes), &codec);
    if (st != ZU_OK || codec == ZU_CODEC_NONE) {
        return Rf_ScalarString(NA_STRING);
    }
    zu_codec_info info;
    memset(&info, 0, sizeof(info));
    info.struct_size = (uint32_t) sizeof(info);
    if (zu_codec_get_info(codec, &info) != ZU_OK || info.name == NULL) {
        return Rf_ScalarString(NA_STRING);
    }
    return Rf_ScalarString(Rf_mkChar(info.name));
}
