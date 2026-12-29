/* The tar writer (roadmap Stage 5, design sections 2 and 5), R-free like
 * the rest of core/.
 *
 * Each member is a POSIX ustar header and the file's bytes, padded to a
 * block; a pax extended header ('x') goes before it when the ustar fields
 * cannot hold the member: a name over 100 bytes or not ASCII (a "path"
 * record), or a size of 8 GiB or more (a "size" record). Nothing depends
 * on the host or the clock: mode 0644, owner and group 0 with no names,
 * the time given, the members in the order added, and two zero blocks at
 * the end with no padding to a record size. The ustar prefix field is
 * never used, so a name is either whole in the name field or in pax.
 *
 * A zuar_tarw owns the output FILE* and the open source file, so
 * zuar_tarw_close() releases both however a call ended, a jump out of the
 * tick callback included. */
#ifndef ZUAR_TARW_H
#define ZUAR_TARW_H

#include <stddef.h>
#include <stdint.h>

#include "zuar_core.h"

/* archive_write(format = "tar", mtime = "fixed"): 1980-01-01 00:00:00 UTC,
 * the time a ZIP written the same way carries (design section 5). */
#define ZUAR_TARW_FIXED_TIME 315532800.0
/* The latest time the 11 octal digits of the mtime field hold. */
#define ZUAR_TARW_MAX_TIME 8589934591.0
/* The longest name written: the bound archive_write() keeps for both
 * formats, which keeps a pax header far under the 1 MiB readers take. */
#define ZUAR_TAR_NAME_MAX 65535u
/* The bytes of the longest header zuar_tarw_header() writes: a pax header
 * block, its records (a path of ZUAR_TAR_NAME_MAX bytes and a size)
 * padded to a block, and the ustar block. */
#define ZUAR_TARW_HEADER_MAX (3u * 512u + 65536u + 512u)

typedef struct zuar_tarw zuar_tarw;

/* Writes the header blocks of one member to out, which holds cap bytes:
 * the pax header and records when needed, then the ustar header. *len is
 * the bytes written, a multiple of 512. name[0..name_len) is the member
 * name in UTF-8, 1 to ZUAR_TAR_NAME_MAX bytes without NUL; size its bytes,
 * at most 2^53; mtime whole seconds since 1970 UTC, 0 to
 * ZUAR_TARW_MAX_TIME (a fraction is dropped). ZUAR_E_UNWRITABLE for a
 * member outside those bounds; ZUAR_E_ARG when cap is too small. */
zuar_status zuar_tarw_header(unsigned char *out, size_t cap, size_t *len,
                             const char *name, size_t name_len,
                             uint64_t size, double mtime);

/* Creates the archive at path, truncating anything there. */
zuar_status zuar_tarw_open(zuar_tarw **out, const char *path,
                           zuar_tick tick, void *tick_ctx);

/* Adds the file at src, which must hold size bytes, as member
 * name[0..name_len), dated mtime. ZUAR_E_OPEN when src cannot be opened,
 * ZUAR_E_READ when it cannot be read or does not hold exactly size bytes,
 * ZUAR_E_WRITE when the archive cannot be written, ZUAR_E_UNWRITABLE as
 * zuar_tarw_header(). */
zuar_status zuar_tarw_add(zuar_tarw *w, const char *name, size_t name_len,
                          const char *src, uint64_t size, double mtime);

/* Writes the two zero blocks that end the archive and closes the file. */
zuar_status zuar_tarw_finish(zuar_tarw *w);

/* Frees the writer, closing any file it holds. NULL is a no-op. */
void zuar_tarw_close(zuar_tarw *w);

#endif
