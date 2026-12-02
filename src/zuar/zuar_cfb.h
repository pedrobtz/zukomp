/* The Compound File Binary reader (roadmap Stage 4, design sections 2 and
 * 6): [MS-CFB] versions 3 and 4, the directory tree, streams by path, FAT
 * and mini-FAT chains. R-free like the rest of core/: ctest/ and the fuzz
 * harness (tools/fuzz/cfb.c) build it without R.
 *
 * Moved from zuxlsx's src/cfb.c (pedrobtz/zuxlsx@ffcb83d, MIT, same
 * maintainer) and kept to its rules: every sector number is checked against
 * the bytes before it is used, sector offsets are computed in 64 bits,
 * every chain walk visits a sector at most once, every directory entry is
 * visited at most once, and a stream's whole chain is walked and checked
 * before the first of its bytes is handed over. What changed: it reads the
 * whole tree rather than the root's streams, from a path as well as from
 * memory, through one reading function, with zuarchive's statuses and
 * limits.
 *
 * A zuar_cfb owns everything it uses (its tables, its buffers, the open
 * FILE* of a path), so zuar_cfb_close() releases everything however a call
 * ended, as for zuar_zip.
 */
#ifndef ZUAR_CFB_H
#define ZUAR_CFB_H

#include <stddef.h>
#include <stdint.h>

#include "zuar_core.h"

/* One storage or stream, as the reader decoded it. The root storage is not
 * an entry; its name is the first component of every path. */
typedef struct {
    char *name;      /* UTF-8 path from the root, components joined by "/",
                        NUL-terminated, owned by the reader */
    size_t name_len; /* bytes of name, without the NUL */
    uint64_t size;   /* a stream's declared bytes; 0 for a storage */
    zuar_entry_type type; /* ZUAR_TYPE_FILE (stream) or ZUAR_TYPE_DIR */
    int has_mtime;   /* the entry's modified time is not zero */
    double mtime;    /* seconds since 1970-01-01 00:00:00 UTC */
    uint32_t start;  /* first sector (or mini sector) of a stream */
} zuar_cfb_entry;

typedef struct zuar_cfb zuar_cfb;

/* Opens the Compound File in mem[0..len) when path is NULL, or the file at
 * path otherwise. Reads the header, the FAT, the directory, the mini-FAT
 * and the mini stream's chain, and walks the directory tree, before
 * anything is read from a stream. Refused at open: a header the format
 * does not allow, a chain that loops or leaves the file, a tree entry
 * reached twice or out of range (ZUAR_E_MALFORMED); a name that is empty
 * or holds U+0000 or "/" (ZUAR_E_NAME); a stream declaring more bytes than
 * the file holds (ZUAR_E_MALFORMED); then max_entries (entries listed),
 * max_name (bytes of a path) and max_total (declared bytes of all
 * streams). *out is NULL unless the status is ZUAR_OK. mem must outlive
 * the reader. */
zuar_status zuar_cfb_open(zuar_cfb **out, const unsigned char *mem,
                          size_t len, const char *path,
                          const zuar_limits *limits);

/* Frees the reader and closes its file. NULL is a no-op. */
void zuar_cfb_close(zuar_cfb *c);

/* 3 or 4: the major version, which sets the sector size (512 or 4096). */
int zuar_cfb_version(const zuar_cfb *c);

size_t zuar_cfb_count(const zuar_cfb *c);

/* The i-th entry, or NULL past the end. Entries are in the tree's order:
 * each storage's children in the order [MS-CFB] 2.6.4 sorts them (the
 * red-black tree read in order), each storage followed by its own
 * children. */
const zuar_cfb_entry *zuar_cfb_entry_at(const zuar_cfb *c, size_t i);

/* The index of the entry whose path is name[0..len), byte for byte:
 * ZUAR_E_NO_MEMBER when none is; ZUAR_E_DUPLICATE when another entry's
 * path is the same once ASCII letters are upper-cased ([MS-CFB] 2.6.4
 * compares names case-insensitively, so such siblings are one name). */
zuar_status zuar_cfb_find(const zuar_cfb *c, const char *name, size_t len,
                          size_t *index);

/* The checks made before an entry is read: max_member. */
zuar_status zuar_cfb_check(const zuar_cfb *c, size_t index);

/* Reads entry index after zuar_cfb_check(), handing its bytes to sink in
 * pieces of exactly chunk bytes (the last may be shorter), or, when chunk
 * is 0, in pieces of the reader's choosing. The stream's whole chain is
 * walked and checked first, so a malformed chain hands over nothing. A
 * storage has no bytes. *delivered counts the bytes sink accepted,
 * whatever the status: never more than the declared size, and a short
 * last chunk only once every byte has been read. */
zuar_status zuar_cfb_stream(zuar_cfb *c, size_t index, size_t chunk,
                            zuar_sink sink, void *ctx, uint64_t *delivered);

/* Helpers exposed for ctest/. */

/* A FILETIME ([MS-DTYP] 2.3.3: 100-nanosecond intervals since 1601-01-01
 * UTC) as seconds since 1970-01-01 UTC. */
double zuar_filetime(uint64_t ft);

/* Writes the n UTF-16LE code units at s as UTF-8 to out, which holds at
 * least 3 * n bytes, an unpaired surrogate becoming U+FFFD (as Python's
 * "replace" does); returns the bytes written. */
size_t zuar_utf16le_to_utf8(const unsigned char *s, size_t n, char *out);

#endif
