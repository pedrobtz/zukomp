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
    ZUAR_PATH_TRAILING = 8,  /* windows: a component ending in "." or " " */
    ZUAR_PATH_OUTSIDE = 9    /* a link target leading out of the root, or
                                to the root itself */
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

/* Checks the target of a symbolic link member, target[0..tlen) as the
 * archive stores it, for the link at member[0..mlen), a path that
 * zuar_path_clean() has cleaned. The target is resolved from the link's
 * own directory without touching the file system, so it must stay inside
 * the root on its own terms: no NUL, backslash or colon, not absolute
 * (each ZUAR_E_PATH with that reason), "." and empty components dropped,
 * ".." only before the first name (ZUAR_PATH_DOTDOT otherwise: past a
 * name, ".." could climb out of whatever that name turns out to be, such
 * as another link), and no more ".." than the link has directories above
 * it, nor a target that is the root itself (ZUAR_PATH_OUTSIDE); with
 * windows = 1, the names Windows aliases as in zuar_path_clean(). The
 * leading ".." climb directories the extraction itself creates, which
 * zuar_fs_mkdirs() never lets be links.
 *
 * On ZUAR_OK, rel_out (at least tlen + 1 bytes) holds the target in its
 * plain form ("../" repeated, then the names joined by "/"; "." for the
 * link's own directory), the link's new contents, and resolved (at least mlen + tlen + 2 bytes) the path it
 * points to from the root; both NUL-terminated, with their lengths. */
zuar_status zuar_link_resolve(const char *member, size_t mlen,
                              const char *target, size_t tlen, int windows,
                              char *rel_out, size_t *rel_len,
                              char *resolved, size_t *res_len,
                              zuar_path_reason *why);

/* Creates a symbolic link at root + "/" + rel[0..len) holding
 * target[0..tlen) (a plain relative target from zuar_link_resolve()),
 * after the directories above it exist. ZUAR_E_EXISTS when anything is
 * at that path already; ZUAR_E_PRIVILEGE when the process may not create
 * symbolic links (on Windows, without the privilege or Developer Mode;
 * elsewhere, a file system that refuses them); ZUAR_E_WRITE for any other
 * failure. On Windows the link is made a directory link when is_dir is
 * 1, and the target's "/" become "\\". */
zuar_status zuar_fs_symlink(const char *root, const char *rel, size_t len,
                            const char *target, size_t tlen, int is_dir);

/* root + "/" + rel[0..len), NUL-terminated, in memory the caller frees;
 * NULL when an allocation fails. */
char *zuar_path_join(const char *root, const char *rel, size_t len);

/* Creates the directories of rel[0..len), a cleaned path, under root, one
 * component at a time: all of them when last is 1, all but the last
 * component when it is 0 (the directories a file needs). A component that
 * exists already must be a directory, not a symbolic link to one
 * (ZUAR_E_EXISTS otherwise): it is checked with lstat(), and on Windows
 * with GetFileAttributesW() refusing any reparse point (a symbolic link or
 * a junction), so a link planted on the way cannot redirect the
 * extraction. */
zuar_status zuar_fs_mkdirs(const char *root, const char *rel, size_t len,
                           int last);

/* Creates the file at path for writing, failing with ZUAR_E_EXISTS if
 * anything is there already, a symbolic link included. */
zuar_status zuar_fs_create(const char *path, FILE **out);

/* zuar_fs_regular() from zuar_fs.h, for the R glue, which cannot include
 * <windows.h>: 1 for a regular file (a link followed), 0 for anything
 * else (a directory, a device, a FIFO, a socket), -1 when path cannot be
 * examined. archive_write() refuses the 0s before opening anything (#50). */
int zuar_fs_is_regular(const char *path);

/* remove() under zuar_fs.h's path rule (UTF-16 on Windows, the bytes
 * elsewhere): 0 on success, -1 with errno set. */
int zuar_fs_remove(const char *path);

#endif
