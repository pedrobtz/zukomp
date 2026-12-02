/* See zuar_path.h. No R headers. */
#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif

#include "zuar_path.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

#if defined(_WIN32)
#include <direct.h>
#define zuar_mkdir(p) _mkdir(p)
#define zuar_lstat(p, s) stat((p), (s))
#else
#include <fcntl.h>
#include <unistd.h>
#define zuar_mkdir(p) mkdir((p), 0777)
#define zuar_lstat(p, s) lstat((p), (s))
#endif

#ifndef S_ISDIR
#define S_ISDIR(m) (((m) & S_IFMT) == S_IFDIR)
#endif

static int ascii_lower(int c)
{
    return (c >= 'A' && c <= 'Z') ? c - 'A' + 'a' : c;
}

/* Windows' device names, which open the device whatever directory they
 * are in and whatever follows a dot ("aux.c"); trailing spaces before the
 * dot are ignored. The list and the rule are Go's (path/filepath,
 * isReservedName). */
static int reserved_name(const char *s, size_t n)
{
    static const char *const names[] = {"con", "prn", "aux", "nul",
                                        "conin$", "conout$"};
    size_t base = 0;

    while (base < n && s[base] != '.') {
        base++;
    }
    while (base > 0 && s[base - 1] == ' ') {
        base--;
    }
    for (size_t k = 0; k < sizeof names / sizeof names[0]; k++) {
        size_t m = strlen(names[k]);
        if (base == m) {
            size_t i = 0;
            while (i < m && ascii_lower((unsigned char)s[i]) == names[k][i]) {
                i++;
            }
            if (i == m) {
                return 1;
            }
        }
    }
    /* COM1 to COM9 and LPT1 to LPT9. */
    if (base == 4 && s[3] >= '1' && s[3] <= '9') {
        char p[3];
        for (int i = 0; i < 3; i++) {
            p[i] = (char)ascii_lower((unsigned char)s[i]);
        }
        if (memcmp(p, "com", 3) == 0 || memcmp(p, "lpt", 3) == 0) {
            return 1;
        }
    }
    return 0;
}

zuar_status zuar_path_clean(const char *name, size_t len, int windows,
                            char *out, size_t *out_len,
                            zuar_path_reason *why)
{
    zuar_path_reason r = ZUAR_PATH_OK;
    size_t o = 0, i = 0;

    if (out_len != NULL) {
        *out_len = 0;
    }
    if (why != NULL) {
        *why = ZUAR_PATH_OK;
    }
    if ((name == NULL && len > 0) || out == NULL || out_len == NULL ||
        why == NULL) {
        return ZUAR_E_ARG;
    }
    out[0] = '\0';
    for (size_t k = 0; k < len && r == ZUAR_PATH_OK; k++) {
        if (name[k] == '\0') {
            r = ZUAR_PATH_NUL;
        } else if (name[k] == '\\') {
            r = ZUAR_PATH_BACKSLASH;
        }
    }
    if (r == ZUAR_PATH_OK && len > 0 && name[0] == '/') {
        r = ZUAR_PATH_ABSOLUTE;
    }
    for (size_t k = 0; k < len && r == ZUAR_PATH_OK; k++) {
        if (name[k] == ':') {
            r = ZUAR_PATH_COLON;
        }
    }
    /* Component by component: name[i..j). */
    while (r == ZUAR_PATH_OK && i < len) {
        size_t j = i;
        while (j < len && name[j] != '/') {
            j++;
        }
        if (j - i == 0 || (j - i == 1 && name[i] == '.')) {
            /* "a//b" and "a/./b" are "a/b". */
        } else if (j - i == 2 && name[i] == '.' && name[i + 1] == '.') {
            r = ZUAR_PATH_DOTDOT;
        } else if (windows && (name[j - 1] == '.' || name[j - 1] == ' ')) {
            r = ZUAR_PATH_TRAILING;
        } else if (windows && reserved_name(name + i, j - i)) {
            r = ZUAR_PATH_RESERVED;
        } else {
            if (o > 0) {
                out[o++] = '/';
            }
            memcpy(out + o, name + i, j - i);
            o += j - i;
        }
        i = j + 1;
    }
    if (r == ZUAR_PATH_OK && o == 0) {
        r = ZUAR_PATH_EMPTY;
    }
    if (r != ZUAR_PATH_OK) {
        out[0] = '\0';
        *why = r;
        return ZUAR_E_PATH;
    }
    out[o] = '\0';
    *out_len = o;
    return ZUAR_OK;
}

char *zuar_path_join(const char *root, const char *rel, size_t len)
{
    size_t n;
    char *p;

    if (root == NULL || (rel == NULL && len > 0)) {
        return NULL;
    }
    n = strlen(root);
    if (len > (size_t)-1 - n - 2) {
        return NULL;
    }
    p = malloc(n + len + 2);
    if (p == NULL) {
        return NULL;
    }
    memcpy(p, root, n);
    p[n] = '/';
    if (len > 0) {
        memcpy(p + n + 1, rel, len);
    }
    p[n + 1 + len] = '\0';
    return p;
}

zuar_status zuar_fs_mkdirs(const char *root, const char *rel, size_t len,
                           int last)
{
    char *p;
    size_t n;
    zuar_status st = ZUAR_OK;

    p = zuar_path_join(root, rel, len);
    if (p == NULL) {
        return root == NULL ? ZUAR_E_ARG : ZUAR_E_NOMEM;
    }
    n = strlen(root) + 1;
    /* Each prefix of rel that ends before a "/" (and rel itself when last
     * is 1) is a directory to create. */
    for (size_t k = 0; k <= len && st == ZUAR_OK; k++) {
        struct stat sb;
        if (!(k == len ? last : rel[k] == '/') || k == 0) {
            continue;
        }
        p[n + k] = '\0';
        errno = 0;
        if (zuar_mkdir(p) != 0) {
            int e = errno;
            if (e == EEXIST || e == EISDIR) {
                /* An existing directory is used; anything else, a
                 * symbolic link to a directory included (it could point
                 * outside root), is refused. */
                if (zuar_lstat(p, &sb) != 0 || !S_ISDIR(sb.st_mode)) {
                    st = ZUAR_E_EXISTS;
                }
            } else if (e == ENOMEM) {
                st = ZUAR_E_NOMEM;
            } else if (e == ENOTDIR) {
                /* A file where a directory of the path should be. */
                st = ZUAR_E_EXISTS;
            } else {
                st = ZUAR_E_WRITE;
            }
        }
        if (k < len) {
            p[n + k] = '/';
        }
    }
    free(p);
    return st;
}

zuar_status zuar_fs_create(const char *path, FILE **out)
{
    FILE *f = NULL;
    int e;

    if (out == NULL) {
        return ZUAR_E_ARG;
    }
    *out = NULL;
    if (path == NULL) {
        return ZUAR_E_ARG;
    }
    errno = 0;
#if defined(_WIN32)
    /* "x": C11's exclusive creation, which the UCRT supports. */
    f = fopen(path, "wbx");
#else
    {
        /* O_EXCL with O_CREAT also refuses a symbolic link, dangling or
         * not, so nothing is written through one. */
        int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0666);
        if (fd >= 0) {
            f = fdopen(fd, "wb");
            if (f == NULL) {
                e = errno;
                close(fd);
                remove(path);
                errno = e;
            }
        }
    }
#endif
    if (f == NULL) {
        e = errno;
        if (e == EEXIST || e == EISDIR) {
            return ZUAR_E_EXISTS;
        }
        if (e == ENOMEM) {
            return ZUAR_E_NOMEM;
        }
        if (e == ENOTDIR) {
            return ZUAR_E_EXISTS;
        }
        return ZUAR_E_WRITE;
    }
    *out = f;
    return ZUAR_OK;
}
