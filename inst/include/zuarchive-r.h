/* zuarchive's R-facing linkage header (roadmap Stage 7).
 *
 * Include this instead of zuarchive.h when your package reaches zuarchive
 * through R's registered C callables rather than by linking
 * libzuarchive.a. It includes zuarchive.h and adds the one piece that
 * needs R: resolving the function table.
 *
 *     #include <zuarchive-r.h>
 *
 *     const zuarchive_api_v1 *api = zuarchive_api();
 *     if (api == NULL) { ... this zuarchive has another ABI version ... }
 *     zuar_archive *a = NULL;
 *     zuar_status st = api->open_mem(&a, bytes, n, ZUAR_FORMAT_NONE, NULL);
 *
 * DESCRIPTION needs both
 *
 *     Imports:   zuarchive   # loads the DLL that registers the callable
 *     LinkingTo: zuarchive   # puts these headers on the include path
 *
 * and NAMESPACE a real import directive (importFrom(zuarchive,
 * archive_open), say), which is what loads zuarchive's namespace, and so
 * its DLL, before yours.
 */
#ifndef ZUARCHIVE_R_H
#define ZUARCHIVE_R_H

#include <R.h>
#include <Rinternals.h>
#include <R_ext/Rdynload.h>

#include "zuarchive.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Resolves the table once and caches it. Call it on R's main thread, where
 * an R error is safe (from R_init_<pkg>, or a .Call entry point before it
 * holds any native resource): R_GetCCallable() raises an error when
 * zuarchive's DLL is not loaded. The table it returns may then be used
 * from any thread (zuarchive.h). NULL when the zuarchive loaded has
 * another ABI version, or a smaller table than this header describes (an
 * older zuarchive); a NULL is not cached.
 *
 * static inline, so a translation unit that includes this header without
 * calling it has no unused-function warning. The cast goes through a union:
 * casting DL_FUNC to the real signature directly is refused by
 * -Wcast-function-type under -Wextra -Werror. */
static inline const zuarchive_api_v1 *zuarchive_api(void)
{
    static const zuarchive_api_v1 *cached = NULL;
    if (cached == NULL) {
        union {
            DL_FUNC fn;
            const zuarchive_api_v1 *(*get)(uint32_t);
        } resolve;
        resolve.fn = R_GetCCallable("zuarchive", "zuarchive_get_api");
        if (resolve.fn != NULL) {
            cached = resolve.get((uint32_t)ZUARCHIVE_ABI_VERSION);
            if (cached != NULL &&
                cached->struct_size < (uint32_t)sizeof(zuarchive_api_v1)) {
                cached = NULL;
            }
        }
    }
    return cached;
}

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* ZUARCHIVE_R_H */
