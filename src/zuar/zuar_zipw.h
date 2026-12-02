/* The ZIP writer (roadmap Stage 3, design sections 2 and 5), R-free like
 * the rest of core/, over miniz's mz_zip_writer_* in zukomp's libzukomp.a
 * (design D1, pedrobtz/zukomp#174).
 *
 * miniz lays out each member; this file decides everything that makes the
 * output depend on the inputs alone (design section 2): the members in the
 * order added, no data descriptors (the local header is rewritten with the
 * sizes once they are known), no extra field but ZIP64's, a fixed
 * compression level, the MS-DOS time taken from the time given (zukomp's
 * patched miniz converts it as UTC, without the clock or the time zone),
 * and ZIP64 decided from the inputs before the first byte is written.
 *
 * ZIP64. miniz switches to ZIP64 by itself only part of the time: a member
 * of exactly 0xFFFFFFFF bytes, or exactly 0xFFFF members, would be written
 * without the ZIP64 records their fields then point to. So the caller asks
 * zuar_zipw_needs_zip64() first and opens the writer with its answer, which
 * covers every member size, the member count and the largest the archive
 * could grow to. Two layouts miniz still gets wrong whatever is asked (see
 * zuar_zipw_entry_ok()) are refused with ZUAR_E_UNWRITABLE once a member is
 * written, so no archive leaves here with a field that reads wrong.
 *
 * A zuar_zipw owns everything it uses: the output FILE*, the open source
 * file, and, through its own allocator, every block miniz allocates, so
 * zuar_zipw_close() frees all of it however a call ended, a jump out of
 * the tick callback included. */
#ifndef ZUAR_ZIPW_H
#define ZUAR_ZIPW_H

#include <stddef.h>
#include <stdint.h>

#include "zuar_core.h"

/* The 32-bit and 16-bit field limits of APPNOTE.TXT 4.4.8, 4.4.9, 4.4.16,
 * 4.4.21, 4.4.22: a field holding all ones means "see the ZIP64 record". */
#define ZUAR_ZIP_MAX32 UINT64_C(0xFFFFFFFF)
#define ZUAR_ZIP_MAX16 UINT64_C(0xFFFF)
/* The longest member name the 16-bit name length field holds. */
#define ZUAR_ZIP_NAME_MAX 65535u
/* The DEFLATE level, fixed, so the same bytes deflate the same way. */
#define ZUAR_ZIPW_LEVEL 6
/* archive_write(mtime = "fixed"): 1980-01-01 00:00:00 UTC, the first
 * time the MS-DOS fields can hold (date 0x0021, time 0). */
#define ZUAR_ZIPW_FIXED_TIME 315532800.0

typedef struct zuar_zipw zuar_zipw;

/* Called every 8 MiB of source read, so an R caller can check for an
 * interrupt; it may leave by a jump. NULL for none. */
typedef void (*zuar_tick)(void *ctx);

/* The most bytes one member's data can take: size for stored, size plus
 * DEFLATE's worst-case growth (stored blocks, 5 bytes in 65535) with room
 * to spare for deflate. */
uint64_t zuar_zipw_bound(uint64_t size, int deflate);

/* 1 when an archive of these n members needs ZIP64: n >= 0xFFFF, a member
 * of 0xFFFFFFFF bytes or more, or members whose headers and largest
 * possible data, with the central directory and end records, could reach
 * 0xFFFFFFFF bytes. names_len[i] is member i's name length. */
int zuar_zipw_needs_zip64(size_t n, const uint64_t *sizes,
                          const size_t *name_lens, int deflate);

/* Whether miniz writes a member's central directory entry so that a reader
 * gets its size u, compressed size c and local header offset o back, in an
 * archive written with (zip64 = 1) or without ZIP64. miniz's extra field
 * holds the two sizes whenever u >= 0xFFFFFFFF and nothing for them
 * otherwise, while the header's fields say 0xFFFFFFFF only for what is that
 * large, so (APPNOTE.TXT 4.5.3) a reader takes the wrong bytes for o when
 * u >= 0xFFFFFFFF > c and o >= 0xFFFFFFFF, and finds no c at all when
 * u < 0xFFFFFFFF <= c. */
int zuar_zipw_entry_ok(int zip64, uint64_t u, uint64_t c, uint64_t o);

/* Creates the archive at path, truncating anything there. */
zuar_status zuar_zipw_open(zuar_zipw **out, const char *path, int zip64,
                           zuar_tick tick, void *tick_ctx);

/* Adds the file at src, which must hold size bytes, as member
 * name[0..name_len) (UTF-8, no NUL), stored or DEFLATEd, dated mtime
 * (whole seconds since 1970 UTC). ZUAR_E_OPEN when src cannot be opened,
 * ZUAR_E_READ when it cannot be read or does not hold size bytes,
 * ZUAR_E_WRITE when the archive cannot be written, ZUAR_E_UNWRITABLE when
 * the member cannot be represented (a name too long, a time the platform's
 * time_t cannot hold, or a layout zuar_zipw_entry_ok() refuses). */
zuar_status zuar_zipw_add(zuar_zipw *w, const char *name, size_t name_len,
                          const char *src, uint64_t size, double mtime,
                          int deflate);

/* Writes the central directory and end records and closes the file. */
zuar_status zuar_zipw_finish(zuar_zipw *w);

/* Frees the writer, closing any file it holds. NULL is a no-op. */
void zuar_zipw_close(zuar_zipw *w);

#endif
