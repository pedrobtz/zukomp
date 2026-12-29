/* The tar reader (roadmap Stage 5, design sections 2 and 6): POSIX ustar
 * and pax (extended 'x' and global 'g' headers), GNU tar's old format
 * with its 'L' and 'K' long name and long link records, star, and
 * pre-POSIX (V7) headers. R-free like the rest of core/: ctest/ and the
 * fuzz harness (tools/fuzz/tar.c) build it without R.
 *
 * Every header is read and checked at open, as Go's archive/tar
 * (go1.25.0, reader.go) reads one, and the walk is Go's: a header's
 * checksum (unsigned or signed sum), every numeric field (octal, or GNU's
 * base-256), the pax records (length, "key=value", no NUL in a key or in
 * a path), the header-only types (links, devices, directories, FIFOs)
 * carrying no data whatever their size field says. Where zuarchive is
 * stricter (a pax or GNU record with no entry after it) or differs (global
 * pax headers are checked but not listed or applied), design section 7
 * says so.
 *
 * The input is one stretch of bytes, from memory or a file, read through
 * one read_at(): every member's data must lie wholly inside it at open, so
 * a truncated member refuses the archive before any byte is handed over;
 * the padding after the last member may be cut short, as Go allows.
 *
 * Input that starts with the magic number of gzip, zstd or lz4 and is not
 * a ustar, GNU or star header is a compressed tar (roadmap Stage 6): the
 * reader decodes it through zuar_codec.h, once whole at open (so a corrupt
 * or truncated stream, a checksum that fails or bytes after the end refuse
 * the archive before anything is read) and again from the start for the
 * walk and for each member, never holding more than a buffer of it. The
 * offsets and sizes below are then of the decoded tar. Input that starts
 * with the magic number of bzip2, xz or compress and is not a tar header
 * is ZUAR_E_COMPRESSED, refused, never read as tar.
 *
 * A zuar_tar owns everything it uses, so zuar_tar_close() releases all of
 * it however a call ended, as for zuar_zip and zuar_cfb. */
#ifndef ZUAR_TAR_H
#define ZUAR_TAR_H

#include <stddef.h>
#include <stdint.h>

#include "zuar_core.h"

/* The block size of every tar header and of the data's padding. */
#define ZUAR_TAR_BLOCK 512u
/* The largest pax header or GNU long name record read, as Go's
 * maxSpecialFileSize: past it the archive is ZUAR_E_MALFORMED. */
#define ZUAR_TAR_SPECIAL_MAX (1u << 20)

/* One member, as the reader decoded it. */
typedef struct {
    char *name;      /* UTF-8, NUL-terminated, owned by the reader: the
                        bytes as stored when they are well-formed UTF-8,
                        otherwise read as ISO 8859-1 */
    size_t name_len; /* bytes of name, without the NUL */
    char *link;      /* the link target (UTF-8 as name), "" for none */
    size_t link_len;
    uint64_t size;     /* the member's size: 0 for a header-only type, the
                          expanded size of a sparse file */
    uint64_t stored;   /* bytes of data the archive holds for it */
    uint64_t data_ofs; /* where those bytes start */
    zuar_entry_type type;
    int sparse;        /* a GNU sparse file (old 'S', or pax GNU.sparse.*),
                          listed but not read */
    char typeflag;     /* the header's type flag, '0' for '\0' */
    double mtime;      /* seconds since 1970-01-01 00:00:00 UTC, with the
                          fraction a pax mtime record carries */
} zuar_tar_entry;

typedef struct zuar_tar zuar_tar;

/* Opens the tar in mem[0..len) when path is NULL, or the file at path
 * otherwise, and walks every header before anything is read. Refused at
 * open: ZUAR_E_COMPRESSED (see above); under gzip, zstd or lz4,
 * ZUAR_E_MALFORMED for a stream that is corrupt, cut short or followed by
 * other bytes, ZUAR_E_CRC for one whose checksum fails, ZUAR_E_LIMIT_TOTAL
 * once it decodes to more than max_total bytes and ZUAR_E_LIMIT_RATIO once
 * those bytes are more than max_ratio times the input's (both counted as
 * it decodes, before the walk); ZUAR_E_MALFORMED for a header whose
 * checksum or numeric fields are wrong, a pax record that lies about its
 * length, a negative size, a member whose data runs past the end, a
 * partial header block, a zero block followed by a non-zero one, a pax or
 * GNU record larger than ZUAR_TAR_SPECIAL_MAX or with no entry after it;
 * ZUAR_E_NAME for a NUL in a pax path, link path or GNU.sparse.name;
 * then, as each member is reached, max_entries, max_name (bytes of the UTF-8 name) and
 * max_total (the sum of the members' sizes). *out is NULL unless the
 * status is ZUAR_OK. mem must outlive the reader. */
zuar_status zuar_tar_open(zuar_tar **out, const unsigned char *mem,
                          size_t len, const char *path,
                          const zuar_limits *limits);

/* Frees the reader and closes its file. NULL is a no-op. */
void zuar_tar_close(zuar_tar *t);

size_t zuar_tar_count(const zuar_tar *t);

/* The i-th member in archive order, or NULL past the end. */
const zuar_tar_entry *zuar_tar_entry_at(const zuar_tar *t, size_t i);

/* The index of the one member whose UTF-8 name is name[0..len):
 * ZUAR_E_NO_MEMBER when none is, ZUAR_E_DUPLICATE when several are. */
zuar_status zuar_tar_find(const zuar_tar *t, const char *name, size_t len,
                          size_t *index);

/* The checks made before a member is read: a sparse file or a member of
 * another kind (ZUAR_TYPE_OTHER) is ZUAR_E_UNSUPPORTED, then max_member
 * against its size. */
zuar_status zuar_tar_check(const zuar_tar *t, size_t index);

/* Reads member index after zuar_tar_check(), handing its bytes to sink in
 * pieces of exactly chunk bytes (the last may be shorter), or, when chunk
 * is 0, in pieces of the reader's choosing. Directories and links have no
 * bytes. *delivered counts the bytes sink accepted, whatever the status;
 * a file that shrank since it was opened is ZUAR_E_MALFORMED once its
 * bytes run out. */
zuar_status zuar_tar_stream(zuar_tar *t, size_t index, size_t chunk,
                            zuar_sink sink, void *ctx, uint64_t *delivered);

/* Helpers exposed for ctest/ and the fuzz harness. */

/* Go's parseNumeric: field[0..n) as base-256 when its first byte has the
 * high bit set (two's complement, the second-highest bit the sign), else
 * as octal with leading and trailing spaces and NULs trimmed and the rest
 * cut at the first NUL. 0 on success with *out set; -1 for a value that
 * is not octal or does not fit in 63 bits. */
int zuar_tar_numeric(const unsigned char *field, size_t n, int64_t *out);

/* Go's parsePAXTime: "[-]seconds[.fraction]" in decimal, the fraction to
 * at most nine digits (the rest ignored). 0 on success, -1 otherwise. */
int zuar_tar_pax_time(const char *s, size_t n, double *out);

/* The header's checksum: 1 when the octal chksum field equals the sum of
 * the block's bytes, with the field itself counted as spaces, read either
 * unsigned or signed (as historic writers did). */
int zuar_tar_checksum_ok(const unsigned char *block);

/* Which compressor's magic number buf[0..n) starts with: "gzip", "bzip2",
 * "xz", "zstd", "lz4", "compress", or NULL for none. */
const char *zuar_tar_compressed(const unsigned char *buf, size_t n);

/* n bytes at pos of member index's data, pos + n inside its size (a
 * file; ZUAR_E_ARG otherwise), all or none: what zuar_tar_stream() reads,
 * for the pull reader of zuarchive.h. A plain tar is read where the bytes
 * are; a compressed one through the one decoder, which a read before the
 * last position rewinds, so members read in turn are correct but each
 * rewind decodes again from the start. */
zuar_status zuar_tar_member_data(zuar_tar *t, size_t index, uint64_t pos,
                                 unsigned char *dst, size_t n);

#endif
