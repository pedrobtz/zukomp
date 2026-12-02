/* libzukomp.a: lz4 lz4frame.c, renamed (zu_archive.h), with lz4's xxHash
   namespace and NDEBUG as src/Makevars gives the shared object. */
#define ZU_INT_LZ4_TU 1
#include "zu_archive.h"
#include "../vendor/lz4/lz4frame.c"
