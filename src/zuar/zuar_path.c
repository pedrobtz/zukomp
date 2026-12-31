/* See zuar_path.h. No R headers. */
#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif

/* Windows Vista (0x0600), before any header: <winbase.h> declares
 * CreateSymbolicLinkW() only from there, and rtools40's mingw-w64 (R 4.1)
 * defaults to 0x0502. Undeclared, the call became an implicit cdecl int
 * function, which links on x64 but not on i386, where the import is the
 * stdcall _CreateSymbolicLinkW@12 (#237). The first header that reads it
 * fixes the value for the whole file, so it has to come first. */
#if defined(_WIN32) && (!defined(_WIN32_WINNT) || _WIN32_WINNT < 0x0600)
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif

#include "zuar_path.h"
#include "zuar_fs.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

#ifndef S_ISDIR
#define S_ISDIR(m) (((m) & S_IFMT) == S_IFDIR)
#endif

/* The file system calls, under zuar_fs.h's rule: UTF-16 through the wide
 * functions on Windows, the bytes unchanged elsewhere. Each returns 0 or
 * -1 with errno set, as the call it stands for. */
#if defined(_WIN32)
#include <direct.h>
#include <fcntl.h>
#include <io.h>

static int zuar_mkdir(const char *p)
{
    wchar_t *w = zuar_wide_path(p);
    int r, e;
    if (w == NULL) {
        return -1;
    }
    r = _wmkdir(w);
    e = errno;
    free(w);
    errno = e;
    return r;
}

/* 1 when p is a directory, 0 when it is something else or nothing. As
 * lstat() does elsewhere, a link is not a directory here: a symbolic
 * link, a junction or any other reparse point is refused, so extraction
 * never writes through one (#47). */
static int zuar_is_dir(const char *p)
{
    wchar_t *w = zuar_wide_path(p);
    DWORD a;
    if (w == NULL) {
        return 0;
    }
    a = GetFileAttributesW(w);
    free(w);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) != 0 &&
           (a & FILE_ATTRIBUTE_REPARSE_POINT) == 0;
}

int zuar_fs_remove(const char *path)
{
    wchar_t *w = zuar_wide_path(path);
    int r, e;
    if (w == NULL) {
        return -1;
    }
    r = _wremove(w);
    e = errno;
    free(w);
    errno = e;
    return r;
}
#else
#include <fcntl.h>
#include <unistd.h>

static int zuar_mkdir(const char *p)
{
    return mkdir(p, 0777);
}

/* lstat(): a symbolic link to a directory is not a directory here. */
static int zuar_is_dir(const char *p)
{
    struct stat sb;
    return lstat(p, &sb) == 0 && S_ISDIR(sb.st_mode);
}

int zuar_fs_remove(const char *path)
{
    return remove(path);
}
#endif

int zuar_fs_is_regular(const char *path)
{
    return zuar_fs_regular(path);
}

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
                if (!zuar_is_dir(p)) {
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
    {
        /* Not _wfopen(path, "wbx"): its exclusive creation follows a
         * dangling symbolic link and creates the target, outside exdir.
         * CREATE_NEW with FILE_FLAG_OPEN_REPARSE_POINT acts on the link
         * itself, so any link, junction or file at path is EEXIST, as
         * O_CREAT | O_EXCL is elsewhere (#47, #63). */
        wchar_t *w = zuar_wide_path(path);
        if (w != NULL) {
            HANDLE h = CreateFileW(w, GENERIC_WRITE, 0, NULL, CREATE_NEW,
                                   FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
            if (h == INVALID_HANDLE_VALUE) {
                DWORD le = GetLastError();
                if (le == ERROR_FILE_EXISTS || le == ERROR_ALREADY_EXISTS) {
                    errno = EEXIST;
                } else if (le == ERROR_ACCESS_DENIED &&
                           GetFileAttributesW(w) != INVALID_FILE_ATTRIBUTES) {
                    /* A directory, or a link to one, holds the name. */
                    errno = EEXIST;
                } else if (le == ERROR_NOT_ENOUGH_MEMORY || le == ERROR_OUTOFMEMORY) {
                    errno = ENOMEM;
                } else if (le == ERROR_PATH_NOT_FOUND || le == ERROR_FILE_NOT_FOUND) {
                    errno = ENOENT;
                } else {
                    errno = EACCES;
                }
            } else {
                int fd = _open_osfhandle((intptr_t)h, _O_WRONLY | _O_BINARY);
                if (fd < 0) {
                    e = errno;
                    CloseHandle(h);
                    DeleteFileW(w);
                    errno = e;
                } else {
                    f = _fdopen(fd, "wb");
                    if (f == NULL) {
                        e = errno;
                        _close(fd);
                        DeleteFileW(w);
                        errno = e;
                    }
                }
            }
            e = errno;
            free(w);
            errno = e;
        }
    }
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

zuar_status zuar_link_resolve(const char *member, size_t mlen,
                              const char *target, size_t tlen, int windows,
                              char *rel_out, size_t *rel_len,
                              char *resolved, size_t *res_len,
                              zuar_path_reason *why)
{
    zuar_path_reason r = ZUAR_PATH_OK;
    size_t up = 0, names = 0, depth = 0, keep, o = 0, ro = 0, i = 0;

    if (why != NULL) {
        *why = ZUAR_PATH_OK;
    }
    if ((member == NULL && mlen > 0) || (target == NULL && tlen > 0) ||
        rel_out == NULL || rel_len == NULL || resolved == NULL ||
        res_len == NULL || why == NULL) {
        return ZUAR_E_ARG;
    }
    *rel_len = 0;
    *res_len = 0;
    rel_out[0] = '\0';
    resolved[0] = '\0';
    if (tlen == 0) {
        r = ZUAR_PATH_EMPTY;
    }
    for (size_t k = 0; k < tlen && r == ZUAR_PATH_OK; k++) {
        if (target[k] == '\0') {
            r = ZUAR_PATH_NUL;
        } else if (target[k] == '\\') {
            r = ZUAR_PATH_BACKSLASH;
        }
    }
    if (r == ZUAR_PATH_OK && target[0] == '/') {
        r = ZUAR_PATH_ABSOLUTE;
    }
    for (size_t k = 0; k < tlen && r == ZUAR_PATH_OK; k++) {
        if (target[k] == ':') {
            r = ZUAR_PATH_COLON;
        }
    }
    /* The link's directories: the components of member but its last. */
    for (size_t k = 0; k < mlen; k++) {
        if (member[k] == '/') {
            depth++;
        }
    }
    /* First pass: count the leading ".." and check the names. */
    while (r == ZUAR_PATH_OK && i < tlen) {
        size_t j = i;
        while (j < tlen && target[j] != '/') {
            j++;
        }
        if (j - i == 0 || (j - i == 1 && target[i] == '.')) {
            /* dropped */
        } else if (j - i == 2 && target[i] == '.' && target[i + 1] == '.') {
            if (names > 0) {
                r = ZUAR_PATH_DOTDOT;
            } else {
                up++;
            }
        } else if (windows &&
                   (target[j - 1] == '.' || target[j - 1] == ' ')) {
            r = ZUAR_PATH_TRAILING;
        } else if (windows && reserved_name(target + i, j - i)) {
            r = ZUAR_PATH_RESERVED;
        } else {
            names++;
        }
        i = j + 1;
    }
    if (r == ZUAR_PATH_OK && (up > depth || (up == depth && names == 0))) {
        r = ZUAR_PATH_OUTSIDE;
    }
    if (r != ZUAR_PATH_OK) {
        *why = r;
        return ZUAR_E_PATH;
    }
    /* resolved: the link's first depth - up directories, then the names;
     * rel_out: "../" up times, then the names. */
    keep = depth - up;
    for (size_t k = 0, seen = 0; k < mlen && seen < keep; k++) {
        if (member[k] == '/') {
            seen++;
            if (seen == keep) {
                break;
            }
        }
        resolved[o++] = member[k];
    }
    for (size_t k = 0; k < up; k++) {
        memcpy(rel_out + ro, "../", 3);
        ro += 3;
    }
    i = 0;
    while (i < tlen) {
        size_t j = i;
        while (j < tlen && target[j] != '/') {
            j++;
        }
        if (!(j - i == 0 || (j - i == 1 && target[i] == '.') ||
              (j - i == 2 && target[i] == '.' && target[i + 1] == '.'))) {
            if (o > 0) {
                resolved[o++] = '/';
            }
            memcpy(resolved + o, target + i, j - i);
            o += j - i;
            memcpy(rel_out + ro, target + i, j - i);
            ro += j - i;
            rel_out[ro++] = '/';
        }
        i = j + 1;
    }
    /* Drop the last "/" of rel_out ("../" alone stays ".."). A target
     * that is the link's own directory (".", "./", "././/") has neither a
     * ".." nor a name: its plain form is ".", as bsdtar and GNU tar write
     * it, never the empty string, which no link can hold (#52). */
    if (ro > 0) {
        ro--;
    } else {
        rel_out[ro++] = '.';
    }
    rel_out[ro] = '\0';
    resolved[o] = '\0';
    *rel_len = ro;
    *res_len = o;
    return ZUAR_OK;
}

zuar_status zuar_fs_symlink(const char *root, const char *rel, size_t len,
                            const char *target, size_t tlen, int is_dir)
{
    char *p, *t;
    zuar_status st = ZUAR_OK;

    if (root == NULL || (rel == NULL && len > 0) ||
        (target == NULL && tlen > 0)) {
        return ZUAR_E_ARG;
    }
    p = zuar_path_join(root, rel, len);
    t = malloc(tlen + 1);
    if (p == NULL || t == NULL) {
        free(p);
        free(t);
        return ZUAR_E_NOMEM;
    }
    if (tlen > 0) {
        memcpy(t, target, tlen);
    }
    t[tlen] = '\0';
#if defined(_WIN32)
    {
        /* 0x2, SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE: honoured in
         * Developer Mode (Windows 10 1703 on); older systems refuse the
         * flag, and are asked again without it. */
        DWORD flags = is_dir ? 0x1 : 0x0, err;
        for (size_t k = 0; k < tlen; k++) {
            if (t[k] == '/') {
                t[k] = '\\';
            }
        }
        wchar_t *wp = zuar_wide_path(p), *wt = zuar_wide_path(t);
        if (wp == NULL || wt == NULL) {
            err = errno == ENOMEM ? ERROR_NOT_ENOUGH_MEMORY
                                  : ERROR_NO_UNICODE_TRANSLATION;
        } else if (CreateSymbolicLinkW(wp, wt, flags | 0x2) != 0) {
            err = 0;
        } else {
            err = GetLastError();
            if (err == ERROR_INVALID_PARAMETER &&
                CreateSymbolicLinkW(wp, wt, flags) != 0) {
                err = 0;
            } else if (err == ERROR_INVALID_PARAMETER) {
                err = GetLastError();
            }
        }
        free(wp);
        free(wt);
        if (err == ERROR_PRIVILEGE_NOT_HELD) {
            st = ZUAR_E_PRIVILEGE;
        } else if (err == ERROR_ALREADY_EXISTS ||
                   err == ERROR_FILE_EXISTS ||
                   err == ERROR_PATH_NOT_FOUND) {
            st = ZUAR_E_EXISTS;
        } else if (err == ERROR_NOT_ENOUGH_MEMORY) {
            st = ZUAR_E_NOMEM;
        } else if (err != 0) {
            st = ZUAR_E_WRITE;
        }
    }
#else
    (void)is_dir;
    errno = 0;
    if (symlink(t, p) != 0) {
        int e = errno;
        if (e == EEXIST || e == ENOTDIR || e == ENOENT) {
            st = ZUAR_E_EXISTS;
        } else if (e == EPERM) {
            st = ZUAR_E_PRIVILEGE;
        } else if (e == ENOMEM) {
            st = ZUAR_E_NOMEM;
        } else {
            st = ZUAR_E_WRITE;
        }
    }
#endif
    free(p);
    free(t);
    return st;
}
