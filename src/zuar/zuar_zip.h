/* The ZIP reader (roadmap Stage 2, design sections 2 and 6), R-free like
 * the rest of core/: ctest/ and the fuzz harness (tools/fuzz/zip.c) build
 * it without R, against the miniz in zukomp's libzukomp.a (design D1).
 *
 * miniz finds and walks the central directory (end of central directory
 * record, ZIP64 records and extra fields). Everything after that is here:
 * the limits of design section 6, the bounds and overlap checks, member
 * names, types and times, and the member decoder (stored, DEFLATE through
 * tinfl, Zstandard through zukomp), which the caller pulls from or which
 * pushes each piece to a sink, and which checks the CRC-32 itself.
 *
 * A zuar_zip owns every resource it uses (its memory, the open FILE* of a
 * path, the inflate buffers), so zuar_zip_close() releases everything
 * however a call ended: a sink that never returns (in R, a callback that
 * raises an error) leaks nothing once the caller closes the reader.
 */
#ifndef ZUAR_ZIP_H
#define ZUAR_ZIP_H

#include <stddef.h>
#include <stdint.h>

#include "zuar_core.h"

/* One central directory entry, as the reader decoded it. */
typedef struct {
    char *name;          /* UTF-8, NUL-terminated, owned by the reader */
    size_t name_len;     /* bytes of name, without the NUL */
    size_t stored_len;   /* bytes of the name as the archive stores it */
    uint64_t size;       /* uncompressed bytes, as declared */
    uint64_t compressed; /* compressed bytes, as declared */
    uint64_t header_ofs; /* offset of the member's local header */
    uint64_t end_ofs;    /* the next local header, or the central directory */
    uint32_t crc;        /* CRC-32 of the uncompressed bytes, as declared */
    uint16_t method;     /* APPNOTE.TXT 4.4.5 compression method */
    uint16_t flags;      /* general purpose bit flag */
    int encrypted;       /* flag bit 0 or 6, or method 99 (WinZip AES) */
    zuar_entry_type type;
    double mtime;        /* seconds since 1970-01-01 00:00:00 UTC */
} zuar_zip_entry;

typedef struct zuar_zip zuar_zip;

/* Opens the ZIP in mem[0..len) when path is NULL, or the file at path
 * otherwise, and checks the archive-wide limits and bounds before
 * anything is inflated: max_entries, max_name, max_total (the sum of the
 * declared uncompressed sizes), a NUL byte in a name (ZUAR_E_NAME), every
 * member lying inside the bytes before the central directory, and no two
 * members overlapping. *out is NULL unless the status is ZUAR_OK. mem must
 * outlive the reader. */
zuar_status zuar_zip_open(zuar_zip **out, const unsigned char *mem,
                          size_t len, const char *path,
                          const zuar_limits *limits);

/* Frees the reader and closes its file. NULL is a no-op. */
void zuar_zip_close(zuar_zip *z);

size_t zuar_zip_count(const zuar_zip *z);

/* The i-th entry in central directory order, or NULL past the end. */
const zuar_zip_entry *zuar_zip_entry_at(const zuar_zip *z, size_t i);

/* The index of the one entry whose UTF-8 name is name[0..len):
 * ZUAR_E_NO_MEMBER when none is, ZUAR_E_DUPLICATE when several are. */
zuar_status zuar_zip_find(const zuar_zip *z, const char *name, size_t len,
                          size_t *index);

/* The member checks made before a member is read: encryption, method,
 * max_member, a stored member's two sizes, max_ratio. */
zuar_status zuar_zip_check(const zuar_zip *z, size_t index);

/* Reads member index after zuar_zip_check(), handing its bytes to sink in
 * pieces of exactly chunk bytes (the last may be shorter), or, when chunk
 * is 0, each piece as it is produced. *delivered counts the bytes sink
 * accepted, whatever the status: never more than the declared size. The
 * CRC-32 is compared after the last piece, so on ZUAR_E_CRC the sink has
 * seen every byte. */
zuar_status zuar_zip_stream(zuar_zip *z, size_t index, size_t chunk,
                            zuar_sink sink, void *ctx, uint64_t *delivered);

/* A member read by pulling (design section 5, decided 2026-12-03 in
 * Stage 8): zuar_zip_member_open() runs zuar_zip_check() and reads the
 * local header; zuar_zip_member_read() then fills buf with cap bytes, or
 * fewer only at the member's end, once the member is known whole (decoded
 * to exactly its declared size). The call that finds nothing more
 * compares the CRC-32: ZUAR_OK with *got 0, or ZUAR_E_CRC, so every byte
 * has been handed over before ZUAR_E_CRC, as in zuar_zip_stream(). A
 * failure hands over nothing from the failing call and is returned again
 * by every later call; after the end, ZUAR_OK with *got 0 again. A member
 * owns its decoder and buffers, so several may be open on one reader; each
 * must be freed before zuar_zip_close(). zuar_zip_stream() is a loop over
 * it. */
typedef struct zuar_zip_member zuar_zip_member;

zuar_status zuar_zip_member_open(zuar_zip *z, size_t index,
                                 zuar_zip_member **out);
zuar_status zuar_zip_member_read(zuar_zip_member *m, unsigned char *buf,
                                 size_t cap, size_t *got);
void zuar_zip_member_free(zuar_zip_member *m);

/* mz_version() from the linked miniz, and MZ_VERSION from the miniz.h this
 * file was compiled against: the two must agree, or the declarations do
 * not describe the archive linked. */
const char *zuar_zip_miniz_version(void);
const char *zuar_zip_miniz_header_version(void);

/* Helpers exposed for ctest/. */

/* An MS-DOS date and time (APPNOTE.TXT 4.4.6) read as UTC, normalised as
 * Go's time.Date normalises out-of-range fields. Seconds since 1970. */
double zuar_dos_time(unsigned dos_date, unsigned dos_time);

/* 1 when s[0..n) is well-formed UTF-8 (RFC 3629: no overlong forms, no
 * surrogates, nothing past U+10FFFF). */
int zuar_utf8_valid(const unsigned char *s, size_t n);

/* Writes s[0..n), read as IBM code page 437, as UTF-8 to out, which holds
 * at least 3 * n bytes; returns the bytes written. */
size_t zuar_cp437_to_utf8(const unsigned char *s, size_t n, char *out);

/* The modification time the extra fields in extra[0..len) carry, in
 * seconds since 1970 UTC, as Go's archive/zip reads them: NTFS (0x000a),
 * PKWARE Unix (0x000d), Info-ZIP Unix (0x5855) and extended timestamp
 * (0x5455), the last one present winning. 0 when none is found, with
 * *found set to 0. */
double zuar_extra_mtime(const unsigned char *extra, size_t len, int *found);

#endif
