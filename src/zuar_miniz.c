/* The one place Stage 1 reaches miniz, which comes from zukomp's
 * libzukomp.a (design D1), not from a copy here. Asking miniz for its
 * version pulls the archive's object into zuarchive.so, so the static link
 * is real on every platform: test-abi.R compares the answer with the
 * MZ_VERSION of the miniz.h it was compiled against.
 *
 * No R headers: miniz.h defines macros of its own, and keeping it out of
 * the R glue keeps the two vocabularies apart. */
#include <miniz.h>

const char *zuar_miniz_version(void);

const char *zuar_miniz_version(void)
{
    return mz_version();
}

/* The version miniz.h declared at compile time, for the comparison above. */
const char *zuar_miniz_header_version(void);

const char *zuar_miniz_header_version(void)
{
    return MZ_VERSION;
}
