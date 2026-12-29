/* The archive layer's R-facing linkage header (design-zuarchive.md
 * section 5; part of zukomp since 0.3.0, pedrobtz/zukomp#208).
 *
 * Include this instead of zuarchive.h when your package reaches the
 * archive layer through R's registered C callables rather than by linking
 * libzukomp.a. It includes zuarchive.h and adds the one piece that needs
 * R: resolving the function table, which zukomp registers.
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
 *     Imports:   zukomp   # loads the DLL that registers the callable
 *     LinkingTo: zukomp   # puts these headers on the include path
 *
 * and NAMESPACE a real import directive (importFrom(zukomp, archive_open),
 * say), which is what loads zukomp's namespace, and so its DLL, before
 * yours.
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
 * zukomp's DLL is not loaded, or is a zukomp older than 0.3.0, which has
 * no archive layer. The table it returns may then be used from any thread
 * (zuarchive.h). NULL when the zukomp loaded has another archive ABI
 * version, or a smaller table than this header describes (an older
 * zukomp); a NULL is not cached.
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
        resolve.fn = R_GetCCallable("zukomp", "zuarchive_get_api");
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
