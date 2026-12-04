/* The one rule for every path the core opens, creates or makes (design
 * section 5, decided 2026-12-03 by the maintainer). No R headers.
 *
 * On Windows a path is UTF-8: it is converted to UTF-16 and given to the
 * wide functions (_wfopen() here; _wmkdir(), _wstat64(), _wremove() and
 * CreateSymbolicLinkW() in zuar_path.c), so a name outside the ANSI code
 * page opens, as miniz opened it. A path that is not well-formed UTF-8 is
 * not opened (errno EILSEQ): converting it would name some other file.
 *
 * Elsewhere the bytes go to the C library unchanged. A file name there is
 * bytes, and the caller passes the ones the file system uses: R's glue the
 * native encoding, as R's own file functions do; zuarchive.h's caller
 * UTF-8, which zuar_archive_open_path() checks.
 *
 * The writers read only regular files (zuar_fs_regular()): opening a
 * FIFO blocks, and a device such as /dev/zero measures 0 bytes and never
 * ends (#50).
 *
 * Static inline functions in a header rather than a source file, so the
 * fuzz harnesses, which compile one reader's source each, need nothing
 * more on their command line. */
#ifndef ZUAR_FS_H
#define ZUAR_FS_H

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/types.h>
#if !defined(_WIN32)
#include <unistd.h>
#endif

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <wchar.h>

#ifndef EILSEQ
#define EILSEQ 42
#endif

/* path, UTF-8, as a malloc'd NUL-terminated UTF-16 string; NULL with errno
 * EILSEQ when path is not well-formed UTF-8, ENOMEM out of memory and
 * EINVAL for NULL. */
static inline wchar_t *zuar_wide_path(const char *path)
{
    int n;
    wchar_t *w;

    if (path == NULL) {
        errno = EINVAL;
        return NULL;
    }
    /* MB_ERR_INVALID_CHARS: an ill-formed sequence fails the conversion
     * rather than becoming U+FFFD. */
    n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, NULL, 0);
    if (n <= 0) {
        errno = EILSEQ;
        return NULL;
    }
    w = (wchar_t *)malloc((size_t)n * sizeof(wchar_t));
    if (w == NULL) {
        errno = ENOMEM;
        return NULL;
    }
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, w, n) !=
        n) {
        free(w);
        errno = EILSEQ;
        return NULL;
    }
    return w;
}

/* fopen() under the rule above: NULL with errno set on failure. */
static inline FILE *zuar_fopen(const char *path, const char *mode)
{
    wchar_t *wp, *wm;
    FILE *f;
    int e;

    wp = zuar_wide_path(path);
    if (wp == NULL) {
        return NULL;
    }
    wm = zuar_wide_path(mode);
    if (wm == NULL) {
        e = errno;
        free(wp);
        errno = e;
        return NULL;
    }
    errno = 0;
    f = _wfopen(wp, wm);
    e = errno;
    free(wp);
    free(wm);
    errno = e;
    return f;
}

/* 1 when path names a regular file (a link is followed), 0 when it names
 * something else, -1 when it cannot be examined (errno set). */
static inline int zuar_fs_regular(const char *path)
{
    struct _stat64 sb;
    wchar_t *w = zuar_wide_path(path);
    int r, e;

    if (w == NULL) {
        return -1;
    }
    r = _wstat64(w, &sb);
    e = errno;
    free(w);
    errno = e;
    if (r != 0) {
        return -1;
    }
    return (sb.st_mode & _S_IFMT) == _S_IFREG;
}
#else
static inline FILE *zuar_fopen(const char *path, const char *mode)
{
    return fopen(path, mode);
}

static inline int zuar_fs_regular(const char *path)
{
    struct stat sb;

    if (path == NULL) {
        errno = EINVAL;
        return -1;
    }
    if (stat(path, &sb) != 0) {
        return -1;
    }
    return S_ISREG(sb.st_mode) ? 1 : 0;
}
#endif

/* Up to n bytes of f at ofs into dst: the count read, fewer only at the
 * end of the file or on a failure, which sets *err to 1. A positioned
 * read (pread() on the descriptor) off Windows, so it moves no file
 * offset: a reader opened before fork() reads the same bytes in parent
 * and child (#56), which a seek then read on the shared offset did not.
 * Windows has no fork(): it seeks and reads. The readers' only way into
 * their file once it is open. */
#if defined(_WIN32)
static inline size_t zuar_read_at(FILE *f, uint64_t ofs, void *dst,
                                  size_t n, int *err)
{
    size_t got;
    if (ofs > (uint64_t)INT64_MAX || _fseeki64(f, (__int64)ofs, SEEK_SET) != 0) {
        *err = 1;
        return 0;
    }
    got = fread(dst, 1, n, f);
    if (got < n && ferror(f)) {
        *err = 1;
    }
    return got;
}
#else
static inline size_t zuar_read_at(FILE *f, uint64_t ofs, void *dst,
                                  size_t n, int *err)
{
    size_t got = 0;
    int fd = fileno(f);

    while (got < n) {
        /* At most 1 GiB a call, well inside ssize_t. */
        size_t want = n - got < ((size_t)1 << 30) ? n - got : (size_t)1 << 30;
        ssize_t r;
        if (ofs + got > (uint64_t)INT64_MAX) {
            *err = 1;
            break;
        }
        r = pread(fd, (unsigned char *)dst + got, want, (off_t)(ofs + got));
        if (r < 0) {
            if (errno == EINTR) {
                continue;
            }
            *err = 1;
            break;
        }
        if (r == 0) {
            break;
        }
        got += (size_t)r;
    }
    return got;
}
#endif

#endif
