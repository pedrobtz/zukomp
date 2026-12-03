/* The R-free core of zuarchive: format detection, the limits of design
 * section 6, and the handle internals that need no R. Nothing here includes
 * an R header, so ctest/ can build it into a plain C test binary and later
 * stages can fuzz and mutate it (roadmap Stage 1).
 *
 * Every function reports through a zuar_status; none prints, aborts or
 * exits. The R glue in ../zuarchive.c maps a status to a condition class.
 */
#ifndef ZUAR_CORE_H
#define ZUAR_CORE_H

#include <stddef.h>
#include <stdint.h>

/* What the bytes are. ZUAR_FORMAT_NONE is archive_format()'s NA. */
typedef enum {
    ZUAR_FORMAT_NONE = 0,
    ZUAR_FORMAT_ZIP = 1,
    ZUAR_FORMAT_TAR = 2,
    ZUAR_FORMAT_CFB = 3
} zuar_format;

typedef enum {
    ZUAR_OK = 0,
    ZUAR_E_ARG = 1,     /* a NULL pointer or an out-of-range value */
    ZUAR_E_OPEN = 2,    /* the path could not be opened */
    ZUAR_E_READ = 3,    /* the path opened but could not be read */
    ZUAR_E_NOMEM = 4,   /* an allocation failed */
    ZUAR_E_CHANGED = 5, /* the source no longer holds the format it had */
    ZUAR_E_CLOSED = 6,  /* the handle was released, or never was one */
    /* The readers' statuses (zuar_zip.h, roadmap Stage 2). */
    ZUAR_E_MALFORMED = 7,     /* the bytes break the format's own rules */
    ZUAR_E_ENCRYPTED = 8,     /* an encrypted member, or a masked directory */
    ZUAR_E_UNSUPPORTED = 9,   /* a compression method or feature not read */
    ZUAR_E_CRC = 10,          /* a member's bytes do not match its CRC-32 */
    ZUAR_E_NO_MEMBER = 11,    /* no member has the name asked for */
    ZUAR_E_DUPLICATE = 12,    /* more than one member has that name */
    ZUAR_E_NAME = 13,         /* a member name holds a NUL byte */
    ZUAR_E_LIMIT_ENTRIES = 14, /* zuar_limits.max_entries exceeded */
    ZUAR_E_LIMIT_MEMBER = 15,  /* zuar_limits.max_member exceeded */
    ZUAR_E_LIMIT_TOTAL = 16,   /* zuar_limits.max_total exceeded */
    ZUAR_E_LIMIT_RATIO = 17,   /* zuar_limits.max_ratio exceeded */
    ZUAR_E_LIMIT_NAME = 18,    /* zuar_limits.max_name exceeded */
    ZUAR_E_SINK = 19,          /* the caller's sink asked to stop */
    /* Extraction and writing (zuar_path.h, zuar_zipw.h, roadmap Stage 3). */
    ZUAR_E_WRITE = 20,      /* an output file could not be created or written */
    ZUAR_E_PATH = 21,       /* a member path that is not safe to write */
    ZUAR_E_EXISTS = 22,     /* the extraction target exists already */
    ZUAR_E_UNWRITABLE = 23, /* a member the ZIP writer cannot represent */
    /* tar (zuar_tar.h, zuar_tarw.h, roadmap Stage 5). */
    ZUAR_E_COMPRESSED = 24, /* the input starts with the magic number of a
                               compressor zuarchive does not read (bzip2,
                               xz, compress): see zuar_tar.h */
    ZUAR_E_PRIVILEGE = 25   /* a symbolic link the process may not create
                               (Windows without the privilege) */
} zuar_status;

/* What a member is, for every reader (zuar_zip.h, zuar_cfb.h, zuar_tar.h).
 * Hard links and the other kinds (devices, FIFOs, GNU dump directories,
 * volume labels, unknown type flags) occur only in tar. */
typedef enum {
    ZUAR_TYPE_FILE = 1,
    ZUAR_TYPE_DIR = 2,
    ZUAR_TYPE_SYMLINK = 3,
    ZUAR_TYPE_HARDLINK = 4,
    ZUAR_TYPE_OTHER = 5
} zuar_entry_type;

/* Receives n > 0 bytes of a member from a reader's stream. Returns 0 to go
 * on; anything else stops the stream with ZUAR_E_SINK. */
typedef int (*zuar_sink)(void *ctx, const unsigned char *buf, size_t n);

/* Called by the writers (zuar_zipw.h, zuar_tarw.h) every 8 MiB of source
 * read, so an R caller can check for an interrupt; it may leave by a jump.
 * NULL for none. */
typedef void (*zuar_tick)(void *ctx);

/* Bytes read from the start of an input to detect its format: one tar
 * header block, which holds the furthest magic number (ustar, offset 257). */
#define ZUAR_SNIFF_LEN 512

/* The offsets and lengths of the magic numbers, from the specifications:
 *
 *   ZIP  APPNOTE.TXT 6.3.10, 4.3.7: local file header signature 0x04034b50,
 *        little-endian "PK\3\4", at offset 0; 4.3.16: end of central
 *        directory signature 0x06054b50, "PK\5\6", which an archive with no
 *        members starts with.
 *   tar  POSIX.1-2017 pax, "ustar Interchange Format": magic "ustar\0" and
 *        version "00" at offset 257; GNU tar writes magic "ustar " and
 *        version " \0" (GNU tar manual, "Basic Tar Format", OLDGNU_MAGIC).
 *   CFB  [MS-CFB] 2.2 Compound File Header: Header Signature
 *        D0 CF 11 E0 A1 B1 1A E1 at offset 0.
 */
#define ZUAR_TAR_MAGIC_OFFSET 257
#define ZUAR_TAR_POSIX_END (ZUAR_TAR_MAGIC_OFFSET + 6) /* "ustar\0" */
#define ZUAR_TAR_GNU_END (ZUAR_TAR_MAGIC_OFFSET + 8)   /* "ustar  \0" */

/* The format the first len bytes of buf start with, or ZUAR_FORMAT_NONE.
 * ZIP and CFB are tried before tar: their magic sits at offset 0, where a
 * tar header holds a member name of arbitrary bytes. buf may be NULL only
 * when len is 0. */
zuar_format zuar_detect(const unsigned char *buf, size_t len);

/* The format of the input at mem[0..len) when path is NULL, or of the file
 * at path: zuar_detect() on its first ZUAR_SNIFF_LEN bytes, and when they
 * hold no magic number but start with a gzip, zstd or lz4 one
 * (zuar_codec.h), zuar_detect() on the first ZUAR_SNIFF_LEN bytes they
 * decode to, of which only ZUAR_FORMAT_TAR counts: tar is the one container
 * read inside an outer compression (design section 2). A compressed stream
 * that is corrupt before that many bytes is ZUAR_FORMAT_NONE. The status
 * is ZUAR_E_OPEN, ZUAR_E_READ or ZUAR_E_NOMEM when the input could not be
 * read, and *out ZUAR_FORMAT_NONE then. */
zuar_status zuar_detect_input(const unsigned char *mem, size_t len,
                              const char *path, zuar_format *out);

/* "zip", "tar", "cfb", or NULL for ZUAR_FORMAT_NONE and anything else. */
const char *zuar_format_name(zuar_format format);

/* Reads up to cap bytes from the start of path into buf, setting *got to the
 * count read. The file is opened and closed inside the call: no descriptor
 * outlives it. */
zuar_status zuar_read_head(const char *path, unsigned char *buf, size_t cap,
                           size_t *got);

/* The limits of design section 6, as archive_limits() validated them.
 * Counts and byte sizes are whole numbers; doubles hold them exactly up to
 * 2^53. */
typedef struct {
    double max_entries; /* members, 1 .. INT_MAX */
    double max_member;  /* uncompressed bytes of one member, 1 .. 2^53 */
    double max_total;   /* uncompressed bytes of all members, 1 .. 2^53 */
    double max_ratio;   /* uncompressed / compressed bytes, 1 .. INT_MAX */
    double max_name;    /* bytes of one member name, 1 .. INT_MAX */
} zuar_limits;

#define ZUAR_N_LIMITS 5

/* Fills *out from v[0..4], in the field order above, after checking each
 * value's range again: the R layer checks first and classes the refusal;
 * this is the core's own guard for callers that are not R. */
zuar_status zuar_limits_set(zuar_limits *out, const double *v, size_t n);

/* Where a handle's bytes live. A memory handle's bytes belong to its
 * caller (in R, the raw vector the external pointer protects), so the core
 * holds no pointer to them; a path handle owns a copy of the path. */
typedef enum { ZUAR_SRC_MEM = 1, ZUAR_SRC_PATH = 2 } zuar_source;

typedef struct {
    zuar_source source;
    zuar_format format;  /* what the handle reads the bytes as */
    zuar_format sniffed; /* what zuar_detect() said at open */
    zuar_limits limits;
    char *path; /* ZUAR_SRC_PATH only; owned, NUL-terminated */
} zuar_handle;

/* A new handle, or NULL when an allocation fails or an argument is out of
 * range. path is copied; it must be non-NULL exactly when source is
 * ZUAR_SRC_PATH. */
zuar_handle *zuar_handle_new(zuar_source source, const char *path,
                             zuar_format format, zuar_format sniffed,
                             const zuar_limits *limits);

/* Frees the handle and its path. NULL is a no-op. */
void zuar_handle_free(zuar_handle *h);

/* Detects the handle's bytes as they are now, by zuar_detect_input(): a
 * path handle reopens its path; a memory handle reads mem[0..len). ZUAR_OK when they still detect
 * as at open, ZUAR_E_CHANGED when they do not. */
zuar_status zuar_handle_check(const zuar_handle *h, const unsigned char *mem,
                              size_t len);

#endif
