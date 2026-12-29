/* zuarchive -- the C interface to zukomp's ZIP, tar and Compound File
 * readers (design-zuarchive.md section 5; part of zukomp since 0.3.0,
 * pedrobtz/zukomp#208).
 *
 * This header compiles alone as C99 against <stddef.h> and <stdint.h>: it
 * mentions neither R nor miniz nor zukomp. A package reaches the functions
 * below in one of two ways:
 *
 *   - by linking <zukomp>/lib${R_ARCH}/libzukomp.a alone, which a
 *     consumer's ./configure resolves with system.file("lib",
 *     .Platform$r_arch, package = "zukomp"). DESCRIPTION then needs only
 *     `LinkingTo: zukomp`; zukomp need not be loadable, or even installed,
 *     when the consumer runs. The archive holds these functions beside
 *     miniz and zukomp's codecs (design D1, D6), so a binary that links it
 *     carries one miniz. Call the zuar_archive_*() functions by name, or
 *     through the table zuarchive_static_api() returns.
 *
 *   - through R's registered C callables: include <zuarchive-r.h> and call
 *     zuarchive_api(), with `Imports: zukomp`, `LinkingTo: zukomp` and an
 *     importFrom(zukomp, ...) in NAMESPACE.
 *
 * Both reach the same functions, compiled once: the objects in libzukomp.a
 * are the ones linked into zukomp.so.
 *
 * Threads. Every function here calls no R API, allocates with malloc, never
 * prints, aborts or jumps, and reports through a zuar_status. Distinct
 * archives may be used on distinct threads at once; one archive must be
 * used by one thread at a time.
 *
 * Re-entry. A sink (zuar_archive_stream()) must not call back into the
 * archive it is being fed from: while the call that feeds it runs,
 * zuar_archive_read(), _stream(), _cfb_stream(), _member_open() and
 * zuar_member_read() of a member of that archive return ZUAR_E_BUSY and
 * do nothing; zuar_archive_close() sets the caller's pointer to NULL at
 * once and frees the archive when that call returns. The other functions
 * only look at what open read and may be called. (Each reader streams
 * through buffers of its own, which a nested call would overwrite.)
 *
 * fork(). A path archive reads its file with positioned reads (pread()),
 * which move no file offset, so an archive opened before fork() reads the
 * same bytes in the parent and in the child, each on its own; each
 * process still closes its own copy. (Windows has no fork(): there it
 * seeks and reads.)
 *
 * Copyright (c) 2026 zuarchive authors. MIT licensed; see LICENSE.
 */
#ifndef ZUARCHIVE_H
#define ZUARCHIVE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Bumped only when an existing declaration changes meaning. Appending a
   function to zuarchive_api_v1, or a field to a struct below, bumps
   nothing: struct_size says how much of it the other side has. */
#define ZUARCHIVE_ABI_VERSION 1

/* -- status ------------------------------------------------------------- */

/* ZUAR_OK is 0 and every other value is a refusal; the values are
   permanent. zuar_status_string() describes each. */
typedef enum {
    ZUAR_OK = 0,
    ZUAR_E_ARG = 1,     /* a NULL pointer or an out-of-range value */
    ZUAR_E_OPEN = 2,    /* the path could not be opened */
    ZUAR_E_READ = 3,    /* the path opened but could not be read */
    ZUAR_E_NOMEM = 4,   /* an allocation failed */
    ZUAR_E_CHANGED = 5, /* the source no longer holds the format it had */
    ZUAR_E_CLOSED = 6,  /* the archive was closed, or never was one */
    ZUAR_E_MALFORMED = 7,     /* the bytes break the format's own rules */
    ZUAR_E_ENCRYPTED = 8,     /* an encrypted member, or a masked directory */
    ZUAR_E_UNSUPPORTED = 9,   /* a format, method or feature not read */
    ZUAR_E_CRC = 10,          /* a member's bytes do not match its checksum */
    ZUAR_E_NO_MEMBER = 11,    /* no member has the name asked for */
    ZUAR_E_DUPLICATE = 12,    /* more than one member has that name */
    ZUAR_E_NAME = 13,         /* a member name the format forbids */
    ZUAR_E_LIMIT_ENTRIES = 14, /* max_entries exceeded */
    ZUAR_E_LIMIT_MEMBER = 15,  /* max_member exceeded */
    ZUAR_E_LIMIT_TOTAL = 16,   /* max_total exceeded */
    ZUAR_E_LIMIT_RATIO = 17,   /* max_ratio exceeded */
    ZUAR_E_LIMIT_NAME = 18,    /* max_name exceeded */
    ZUAR_E_SINK = 19,          /* the caller's sink asked to stop */
    ZUAR_E_WRITE = 20,      /* an output file could not be created or written */
    ZUAR_E_PATH = 21,       /* a member path that is not safe to write */
    ZUAR_E_EXISTS = 22,     /* the extraction target exists already */
    ZUAR_E_UNWRITABLE = 23, /* a member the ZIP writer cannot represent */
    ZUAR_E_COMPRESSED = 24, /* bzip2, xz or compress around a tar: not read */
    ZUAR_E_PRIVILEGE = 25,  /* a symbolic link the process may not create */
    ZUAR_E_BUSY = 26        /* the archive is in a call that has not
                               returned: a sink called back into it */
} zuar_status;

/* What the bytes are. ZUAR_FORMAT_NONE asks the open functions to detect
   the format from the magic numbers (design section 5). */
typedef enum {
    ZUAR_FORMAT_NONE = 0,
    ZUAR_FORMAT_ZIP = 1,
    ZUAR_FORMAT_TAR = 2,
    ZUAR_FORMAT_CFB = 3
} zuar_format;

/* What a member is. Hard links and the other kinds (devices, FIFOs, ...)
   occur only in tar; a Compound File storage is a directory. */
typedef enum {
    ZUAR_TYPE_FILE = 1,
    ZUAR_TYPE_DIR = 2,
    ZUAR_TYPE_SYMLINK = 3,
    ZUAR_TYPE_HARDLINK = 4,
    ZUAR_TYPE_OTHER = 5
} zuar_entry_type;

/* Receives n > 0 bytes of a member. Returns 0 to go on; anything else
   stops the stream with ZUAR_E_SINK. */
typedef int (*zuar_sink)(void *ctx, const unsigned char *buf, size_t n);

/* -- limits ------------------------------------------------------------- */

/* The limits of design section 6, as archive_limits() takes them in R. Set
   struct_size to sizeof(zuar_archive_limits) as you compiled it. Counts
   and byte sizes are whole numbers (a double holds them exactly to 2^53):
   max_entries and max_name from 1 to 2^31 - 1, max_member and max_total
   from 1 to 2^53, max_ratio from 1 to 2^31 - 1, not necessarily whole. */
typedef struct {
    uint32_t struct_size;
    double max_entries; /* members in the archive */
    double max_member;  /* uncompressed bytes of one member */
    double max_total;   /* uncompressed bytes of all members */
    double max_ratio;   /* uncompressed / compressed bytes */
    double max_name;    /* bytes of one member name */
} zuar_archive_limits;

/* -- the archive -------------------------------------------------------- */

typedef struct zuar_archive zuar_archive;

/* One member, as zuar_archive_entry_at() describes it. Set struct_size to
   sizeof(zuar_archive_entry) before the call. name points into the
   archive and lives until zuar_archive_close(). */
typedef struct {
    uint32_t struct_size;
    const char *name;     /* UTF-8, NUL-terminated; a Compound File path
                             starts with the root entry's name */
    size_t name_len;      /* bytes of name, without the NUL */
    uint64_t size;        /* uncompressed bytes, as declared */
    uint64_t compressed;  /* bytes the archive holds for it */
    zuar_entry_type type;
    int encrypted;        /* 1 for an encrypted ZIP member */
    int has_mtime;        /* 0 when the format records no time */
    double mtime;         /* seconds since 1970-01-01 00:00:00 UTC */
} zuar_archive_entry;

/* The ABI version this library implements: ZUARCHIVE_ABI_VERSION as it
   was compiled. */
uint32_t zuar_archive_abi_version(void);

/* Fills *out with the defaults archive_limits() has in R. out->struct_size
   must be set; ZUAR_E_ARG when out is NULL or too small. */
zuar_status zuar_archive_limits_default(zuar_archive_limits *out);

/* Opens the archive in mem[0..len). mem is not copied: it must stay
   unchanged until zuar_archive_close(). format ZUAR_FORMAT_NONE detects it;
   a given format must not contradict the magic number the bytes carry
   (ZUAR_E_ARG) and is accepted over bytes with none. limits NULL means the
   defaults. Everything the format checks at open is checked here, as
   archive_open() and archive_list() check it in R (design sections 5 and
   6). *out is set only on ZUAR_OK, and is NULL otherwise. Refusals:
   ZUAR_E_ARG for out NULL, mem NULL with len > 0, an unknown format, a
   limits struct_size too small or a limit out of range;
   ZUAR_E_UNSUPPORTED for bytes with no magic number and no format given;
   then the reader's own statuses. */
zuar_status zuar_archive_open_mem(zuar_archive **out,
                                  const unsigned char *mem, size_t len,
                                  zuar_format format,
                                  const zuar_archive_limits *limits);

/* The same for the file at path, which is opened here and held open, with
   its descriptor, until zuar_archive_close(). path is UTF-8, on every
   system, not the native encoding: on Windows it is converted to UTF-16
   and opened with _wfopen(), so a name outside the ANSI code page opens
   (under R 4.1 too, whose native encoding there is that code page);
   elsewhere its bytes go to fopen() unchanged, which in a UTF-8 locale is
   the same name. ZUAR_E_ARG for path NULL or not well-formed UTF-8 (RFC
   3629), refused before anything is opened; ZUAR_E_OPEN when it cannot be
   opened. */
zuar_status zuar_archive_open_path(zuar_archive **out, const char *path,
                                   zuar_format format,
                                   const zuar_archive_limits *limits);

/* Frees the archive *a points to, closes its file, and sets *a to NULL, so
   a second close through the same pointer does nothing and any later call
   through it is ZUAR_E_CLOSED. a NULL, or *a NULL, is a no-op. Strings an
   entry pointed to are freed; buffers from zuar_archive_read() are not.
   Members still open on it (zuar_archive_member_open()) are not freed but
   lose it: their reads are ZUAR_E_CLOSED until zuar_member_close(). */
void zuar_archive_close(zuar_archive **a);

/* ZUAR_FORMAT_ZIP, _TAR or _CFB; ZUAR_FORMAT_NONE for a NULL archive. */
zuar_format zuar_archive_format(const zuar_archive *a);

/* The number of members (for a Compound File, storages and streams, the
   root entry excepted). ZUAR_E_CLOSED for a NULL archive, ZUAR_E_ARG for
   n NULL. */
zuar_status zuar_archive_count(const zuar_archive *a, size_t *n);

/* Describes member index, in the order archive_list() lists them.
   ZUAR_E_CLOSED for a NULL archive; ZUAR_E_ARG for out NULL, a
   struct_size too small, or index past the end. */
zuar_status zuar_archive_entry_at(const zuar_archive *a, size_t index,
                                  zuar_archive_entry *out);

/* The index of the one member whose UTF-8 name is name[0..len), byte for
   byte (design section 5): ZUAR_E_NO_MEMBER when none is,
   ZUAR_E_DUPLICATE when several are (in a Compound File, also when they
   differ only in ASCII case). ZUAR_E_ARG for name NULL, len 0 or index
   NULL. */
zuar_status zuar_archive_find(const zuar_archive *a, const char *name,
                              size_t len, size_t *index);

/* Reads member index whole into a new buffer of *len bytes, which the
   caller frees with zuar_archive_free_bytes(). The member's checks run
   first (encryption, method, max_member, max_ratio); a directory or link
   reads as 0 bytes, and *out is then a valid pointer still to be freed.
   *out and *len are set only on ZUAR_OK. ZUAR_E_ARG for out or len NULL
   or index past the end; ZUAR_E_NOMEM for a member larger than this
   process can hold. */
zuar_status zuar_archive_read(zuar_archive *a, size_t index,
                              unsigned char **out, size_t *len);

/* Hands member index to sink in pieces of exactly chunk bytes, the last
   possibly shorter, or with chunk 0 in pieces of the reader's choosing,
   as archive_stream() does. *delivered, when not NULL, counts the bytes
   sink accepted, whatever the status. A ZIP member's CRC-32 is known
   after its last byte, so on ZUAR_E_CRC the sink has seen every byte; a
   Compound File stream's chain is checked before its first byte, so on
   ZUAR_E_MALFORMED it has seen none. ZUAR_E_ARG for sink NULL or index
   past the end. A sink that leaves by longjmp leaves the archive busy for
   good: every later call but zuar_archive_close() is ZUAR_E_BUSY, and
   that close cannot tell the jump from a close called inside a sink, so
   it does not free the archive. Return from a sink with a nonzero value to
   stop the stream instead. */
zuar_status zuar_archive_stream(zuar_archive *a, size_t index, size_t chunk,
                                zuar_sink sink, void *ctx,
                                uint64_t *delivered);

/* A Compound File stream by its path below the root entry
   ("EncryptionInfo", "ObjectPool/_1234/Contents"), whole, as
   zuar_archive_read() reads it: zuxlsx's cfb_stream(), the stream named
   byte for byte. ZUAR_E_ARG for an archive that is not a Compound File,
   name NULL or len 0, out or out_len NULL; ZUAR_E_NO_MEMBER and
   ZUAR_E_DUPLICATE as zuar_archive_find(). */
zuar_status zuar_archive_cfb_stream(zuar_archive *a, const char *name,
                                    size_t len, unsigned char **out,
                                    size_t *out_len);

/* -- pulling a member ---------------------------------------------------- */

/* A member read a piece at a time, when the caller asks: what a consumer
   needs that suspends its parser between pieces (zuxlsx's xlsxio stops
   Expat after each row), which a sink cannot serve (design section 5,
   decided 2026-12-03). Every format: a ZIP member keeps its decoder's
   state between calls; a tar member is read where it lies (in a
   compressed tar, through the archive's one decoder, which an earlier
   position rewinds); a Compound File stream is read whole at open, its
   chain checked as zuar_archive_read() checks it, and handed out from
   that copy, so it costs its size in memory. */
typedef struct zuar_member zuar_member;

/* Opens member index for reading. The member's checks run here, as
   zuar_archive_read() runs them (encryption, method, max_member,
   max_ratio, a ZIP local header that does not match, a Compound File
   chain that does not hold), with the same statuses; *out is set only on
   ZUAR_OK, NULL otherwise. A directory or a link is a member of 0 bytes.
   Several members, of one archive or several, may be open at once, each
   with its own state. ZUAR_E_CLOSED for a NULL archive; ZUAR_E_ARG for out
   NULL or index past the end. */
zuar_status zuar_archive_member_open(zuar_archive *a, size_t index,
                                     zuar_member **out);

/* Fills buf with the member's next cap bytes, or fewer only at its end,
   and sets *got. The bytes are the ones zuar_archive_read() returns, in
   order, whatever cap each call asks for. *got 0 with ZUAR_OK is the end,
   and so is every call after it. A ZIP member's CRC-32 is compared on the
   call that finds no more bytes: that call is ZUAR_OK with *got 0, or
   ZUAR_E_CRC, so on ZUAR_E_CRC every byte has already been handed over, as
   zuar_archive_stream() hands every byte to its sink before ZUAR_E_CRC. A
   short read (*got < cap, not 0) comes only once the member is known to be
   whole: decoded to exactly its declared size. Any other failure
   (ZUAR_E_MALFORMED for corrupt data or a member longer or shorter than
   its declared size, ZUAR_E_READ, ZUAR_E_NOMEM) hands over nothing from
   the failing call (*got 0; buf's contents are unspecified) and is
   returned again by every later call. ZUAR_E_CLOSED for a NULL member or
   one whose archive was closed; ZUAR_E_ARG for buf or got NULL or cap 0. */
zuar_status zuar_member_read(zuar_member *m, unsigned char *buf, size_t cap,
                             size_t *got);

/* Frees the member *m points to and sets *m to NULL, so a second close
   does nothing and a read through it is ZUAR_E_CLOSED. m NULL, or *m NULL,
   is a no-op. A member may be closed before or after its archive:
   zuar_archive_close() frees what its open members hold of it, and their
   reads are then ZUAR_E_CLOSED; each member is still closed with this. A
   use through another copy of a freed pointer cannot be detected. */
void zuar_member_close(zuar_member **m);

/* Frees a buffer zuar_archive_read() or zuar_archive_cfb_stream() made.
   NULL is a no-op. Use this rather than free(): the buffer was allocated
   by the C library zuarchive was linked with. */
void zuar_archive_free_bytes(void *p);

/* A short English description of a status. Never NULL; a value outside
   the enum is "unknown status". */
const char *zuar_status_string(zuar_status status);

/* -- the table ---------------------------------------------------------- */

/* The versioned function table, the same functions as above. abi_version
   changes only on a break; struct_size grows when entries are appended,
   so a consumer compiled against an older header reads only the entries it
   knows. */
typedef struct {
    uint32_t abi_version;
    uint32_t struct_size;

    uint32_t (*abi)(void);
    zuar_status (*limits_default)(zuar_archive_limits *out);
    zuar_status (*open_mem)(zuar_archive **out, const unsigned char *mem,
                            size_t len, zuar_format format,
                            const zuar_archive_limits *limits);
    zuar_status (*open_path)(zuar_archive **out, const char *path,
                             zuar_format format,
                             const zuar_archive_limits *limits);
    void (*close)(zuar_archive **a);
    zuar_format (*format)(const zuar_archive *a);
    zuar_status (*count)(const zuar_archive *a, size_t *n);
    zuar_status (*entry_at)(const zuar_archive *a, size_t index,
                            zuar_archive_entry *out);
    zuar_status (*find)(const zuar_archive *a, const char *name, size_t len,
                        size_t *index);
    zuar_status (*read)(zuar_archive *a, size_t index, unsigned char **out,
                        size_t *len);
    zuar_status (*stream)(zuar_archive *a, size_t index, size_t chunk,
                          zuar_sink sink, void *ctx, uint64_t *delivered);
    zuar_status (*cfb_stream)(zuar_archive *a, const char *name, size_t len,
                              unsigned char **out, size_t *out_len);
    void (*free_bytes)(void *p);
    const char *(*status_string)(zuar_status status);
    /* Appended in Stage 8 (2026-12-03): the pull reader. A table whose
       struct_size does not reach member_close lacks them. */
    zuar_status (*member_open)(zuar_archive *a, size_t index,
                               zuar_member **out);
    zuar_status (*member_read)(zuar_member *m, unsigned char *buf,
                               size_t cap, size_t *got);
    void (*member_close)(zuar_member **m);
} zuarchive_api_v1;

/* The table, from libzukomp.a with no R. Never NULL; const and complete
   from the first call, on any thread. Its abi_version and struct_size are
   this header's: the header and the archive are installed together. */
const zuarchive_api_v1 *zuarchive_static_api(void);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* ZUARCHIVE_H */
