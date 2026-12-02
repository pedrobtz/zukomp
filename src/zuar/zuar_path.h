/* Member paths and the file system (roadmap Stage 3, design section 6),
 * R-free like the rest of core/.
 *
 * zuar_path_clean() is the one place that decides whether a member name is
 * safe to write under a directory: archive_extract() runs every member it
 * extracts through it, and archive_write() every name it is given, so an
 * archive zuarchive writes is one zuarchive extracts. The rules are the same
 * on every platform, except that windows = 1 adds the names Windows itself
 * would alias (device names, trailing dots and spaces); the R layer passes
 * the platform it runs on, and the tests pass both.
 *
 * The file system helpers never follow a member name outside the root
 * they are given: they join a cleaned relative path to that root, create
 * directories one component at a time, and create files exclusively, so an
 * existing file (or a second name that the file system folds onto the
 * first, as a case-insensitive one does) is reported, never overwritten. */
#ifndef ZUAR_PATH_H
#define ZUAR_PATH_H

#include <stddef.h>
#include <stdio.h>

#include "zuar_core.h"

/* Why zuar_path_clean() refused a name. */
typedef enum {
    ZUAR_PATH_OK = 0,
    ZUAR_PATH_EMPTY = 1,     /* nothing left once "." and empty parts go */
    ZUAR_PATH_NUL = 2,       /* a NUL byte */
    ZUAR_PATH_BACKSLASH = 3, /* a backslash, a separator on Windows */
    ZUAR_PATH_ABSOLUTE = 4,  /* starts with "/" */
    ZUAR_PATH_COLON = 5,     /* a ":": a drive letter, or a Windows stream */
    ZUAR_PATH_DOTDOT = 6,    /* a ".." component */
    ZUAR_PATH_RESERVED = 7,  /* windows: a device name (CON, NUL, COM1, ...) */
    ZUAR_PATH_TRAILING = 8   /* windows: a component ending in "." or " " */
} zuar_path_reason;

/* Cleans name[0..len), a member name in UTF-8: splits it on "/", drops
 * empty and "." components, and joins the rest with "/" into out, which
 * holds at least len + 1 bytes, NUL-terminated; *out_len is its length.
 * Refuses (ZUAR_E_PATH, with *why set) a name holding NUL, a backslash or
 * a colon, one starting with "/", one with a ".." component, and one with
 * nothing left; with windows = 1, also a component Windows would alias.
 * On ZUAR_OK *why is ZUAR_PATH_OK. */
zuar_status zuar_path_clean(const char *name, size_t len, int windows,
                            char *out, size_t *out_len,
                            zuar_path_reason *why);

/* root + "/" + rel[0..len), NUL-terminated, in memory the caller frees;
 * NULL when an allocation fails. */
char *zuar_path_join(const char *root, const char *rel, size_t len);

/* Creates the directories of rel[0..len), a cleaned path, under root, one
 * component at a time: all of them when last is 1, all but the last
 * component when it is 0 (the directories a file needs). A component that
 * exists already must be a directory, not a symbolic link to one
 * (ZUAR_E_EXISTS otherwise): it is checked with lstat(), so a link planted
 * on the way cannot redirect the extraction. */
zuar_status zuar_fs_mkdirs(const char *root, const char *rel, size_t len,
                           int last);

/* Creates the file at path for writing, failing with ZUAR_E_EXISTS if
 * anything is there already, a symbolic link included. */
zuar_status zuar_fs_create(const char *path, FILE **out);

#endif
