#define R_NO_REMAP
#include <R.h>
#include <Rinternals.h>
#include <R_ext/Rdynload.h>

/* No native routines yet (design §9 step 1). Register the empty table and
 * turn off symbol search now, so every routine later stages add is reached
 * only through registration. */
void R_init_zuarchive(DllInfo *dll)
{
    R_registerRoutines(dll, NULL, NULL, NULL, NULL);
    R_useDynamicSymbols(dll, FALSE);
}
