#if !defined(_WIN32)
/* pread() and fileno() for zuar_fs.h's zuar_read_at(), with a 64-bit
 * off_t on 32-bit Linux. */
#define _FILE_OFFSET_BITS 64
#define _POSIX_C_SOURCE 200809L
#endif

/* See zuar_tarw.h. No R headers. The header layout is POSIX.1-2017's
 * "ustar Interchange Format" and "pax Interchange Format" (pax extended
 * header records "%d %s=%s\n"). */
#include "zuar_tarw.h"
#include "zuar_fs.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BLOCK 512u
#define IO_BUF 65536u
/* The largest size the 11 octal digits of the size field hold. */
#define USTAR_MAX_SIZE UINT64_C(077777777777)
#define MAX_EXACT 9007199254740992.0

struct zuar_tarw {
    FILE *out;
    FILE *src;
    unsigned char *buf; /* IO_BUF bytes, then the header scratch */
    unsigned char *hdr; /* ZUAR_TARW_HEADER_MAX bytes */
    zuar_tick tick;
    void *tick_ctx;
    uint64_t since;
};

/* v in octal, zero-padded to width - 1 digits and a NUL. v fits. */
static void put_octal(unsigned char *p, size_t width, uint64_t v)
{
    p[width - 1] = '\0';
    for (size_t i = width - 1; i > 0; i--) {
        p[i - 1] = (unsigned char)('0' + (v & 7u));
        v >>= 3;
    }
}

static size_t put_decimal(char *p, uint64_t v)
{
    char tmp[24];
    size_t n = 0, k;
    do {
        tmp[n++] = (char)('0' + v % 10u);
        v /= 10u;
    } while (v > 0);
    for (k = 0; k < n; k++) {
        p[k] = tmp[n - 1 - k];
    }
    return n;
}

static size_t decimal_len(uint64_t v)
{
    size_t n = 1;
    while (v >= 10u) {
        v /= 10u;
        n++;
    }
    return n;
}

/* One pax record, "<len> <key>=<value>\n", where <len> counts the whole
 * record, its own digits included. Returns its length; writes it when p is
 * not NULL. */
static size_t pax_record(char *p, const char *key, const char *val,
                         size_t val_len)
{
    size_t body = 1 + strlen(key) + 1 + val_len + 1; /* " k=v\n" */
    size_t d = decimal_len(body);
    size_t n;
    if (decimal_len(body + d) != d) {
        d++;
    }
    n = body + d;
    if (p != NULL) {
        size_t k = put_decimal(p, n);
        p[k++] = ' ';
        memcpy(p + k, key, strlen(key));
        k += strlen(key);
        p[k++] = '=';
        memcpy(p + k, val, val_len);
        k += val_len;
        p[k++] = '\n';
    }
    return n;
}

/* A ustar header block for name[0..name_len) (at most 100 bytes, already
 * cut), with the type flag and size given, its checksum filled in. */
static void ustar_block(unsigned char *b, const char *name, size_t name_len,
                        char flag, uint64_t size, uint64_t mtime)
{
    uint32_t sum = 0;

    memset(b, 0, BLOCK);
    memcpy(b, name, name_len);
    put_octal(b + 100, 8, 0644);         /* mode */
    put_octal(b + 108, 8, 0);            /* uid */
    put_octal(b + 116, 8, 0);            /* gid */
    put_octal(b + 124, 12, size);        /* size */
    put_octal(b + 136, 12, mtime);       /* mtime */
    memset(b + 148, ' ', 8);             /* chksum, as spaces for the sum */
    b[156] = (unsigned char)flag;        /* typeflag */
    memcpy(b + 257, "ustar", 6);         /* magic "ustar\0" */
    memcpy(b + 263, "00", 2);            /* version */
    put_octal(b + 329, 8, 0);            /* devmajor */
    put_octal(b + 337, 8, 0);            /* devminor */
    for (size_t i = 0; i < BLOCK; i++) {
        sum += b[i];
    }
    /* Six digits, NUL, space: the form ustar writers have always used. */
    put_octal(b + 148, 7, sum);
    b[155] = ' ';
}

zuar_status zuar_tarw_header(unsigned char *out, size_t cap, size_t *len,
                             const char *name, size_t name_len,
                             uint64_t size, double mtime)
{
    int ascii = 1, pax_path, pax_size;
    size_t rec = 0, padded, need, cut;
    uint64_t secs;

    if (len != NULL) {
        *len = 0;
    }
    if (out == NULL || len == NULL || (name == NULL && name_len > 0)) {
        return ZUAR_E_ARG;
    }
    if (name_len == 0 || name_len > ZUAR_TAR_NAME_MAX ||
        memchr(name, 0, name_len) != NULL || (double)size > MAX_EXACT ||
        !(mtime >= 0 && mtime < ZUAR_TARW_MAX_TIME + 1)) {
        return ZUAR_E_UNWRITABLE;
    }
    secs = (uint64_t)floor(mtime);
    for (size_t i = 0; i < name_len; i++) {
        if ((unsigned char)name[i] >= 0x80) {
            ascii = 0;
            break;
        }
    }
    pax_path = name_len > 100 || !ascii;
    pax_size = size > USTAR_MAX_SIZE;
    if (pax_path) {
        rec += pax_record(NULL, "path", name, name_len);
    }
    if (pax_size) {
        char digits[24];
        rec += pax_record(NULL, "size", digits, put_decimal(digits, size));
    }
    padded = (rec + BLOCK - 1) / BLOCK * BLOCK;
    need = (rec > 0 ? BLOCK + padded : 0) + BLOCK;
    if (cap < need) {
        return ZUAR_E_ARG;
    }
    if (rec > 0) {
        char *p = (char *)out + BLOCK;
        size_t k = 0;
        memset(out, 0, BLOCK + padded);
        if (pax_path) {
            k += pax_record(p + k, "path", name, name_len);
        }
        if (pax_size) {
            char digits[24];
            k += pax_record(p + k, "size", digits, put_decimal(digits, size));
        }
        ustar_block(out, "././@PaxHeader", 14, 'x', rec, secs);
        out += BLOCK + padded;
    }
    /* The name field: the name, or its first 100 bytes cut back to a
     * UTF-8 character boundary when pax holds it whole. */
    cut = name_len;
    if (cut > 100) {
        cut = 100;
        while (cut > 0 && ((unsigned char)name[cut] & 0xc0u) == 0x80u) {
            cut--;
        }
    }
    ustar_block(out, name, cut, '0', pax_size ? 0 : size, secs);
    *len = need;
    return ZUAR_OK;
}

zuar_status zuar_tarw_open(zuar_tarw **out, const char *path,
                           zuar_tick tick, void *tick_ctx)
{
    zuar_tarw *w;

    if (out != NULL) {
        *out = NULL;
    }
    if (out == NULL || path == NULL) {
        return ZUAR_E_ARG;
    }
    w = calloc(1, sizeof *w);
    if (w == NULL) {
        return ZUAR_E_NOMEM;
    }
    w->tick = tick;
    w->tick_ctx = tick_ctx;
    w->buf = malloc(IO_BUF);
    w->hdr = malloc(ZUAR_TARW_HEADER_MAX);
    if (w->buf == NULL || w->hdr == NULL) {
        zuar_tarw_close(w);
        return ZUAR_E_NOMEM;
    }
    errno = 0;
    w->out = zuar_fopen(path, "wb");
    if (w->out == NULL) {
        int nomem = errno == ENOMEM;
        zuar_tarw_close(w);
        return nomem ? ZUAR_E_NOMEM : ZUAR_E_WRITE;
    }
    *out = w;
    return ZUAR_OK;
}

static zuar_status put(zuar_tarw *w, const void *p, size_t n)
{
    return fwrite(p, 1, n, w->out) == n ? ZUAR_OK : ZUAR_E_WRITE;
}

zuar_status zuar_tarw_add(zuar_tarw *w, const char *name, size_t name_len,
                          const char *src, uint64_t size, double mtime)
{
    size_t hlen = 0;
    uint64_t got = 0;
    zuar_status st;
    int closed;

    if (w == NULL || w->out == NULL || src == NULL) {
        return ZUAR_E_ARG;
    }
    st = zuar_tarw_header(w->hdr, ZUAR_TARW_HEADER_MAX, &hlen, name,
                          name_len, size, mtime);
    if (st != ZUAR_OK) {
        return st;
    }
    /* Only a regular file, as the ZIP writer (#50). */
    if (zuar_fs_regular(src) != 1) {
        return ZUAR_E_OPEN;
    }
    errno = 0;
    w->src = zuar_fopen(src, "rb");
    if (w->src == NULL) {
        return errno == ENOMEM ? ZUAR_E_NOMEM : ZUAR_E_OPEN;
    }
    st = put(w, w->hdr, hlen);
    while (st == ZUAR_OK) {
        size_t n = fread(w->buf, 1, IO_BUF, w->src);
        if (n == 0) {
            if (ferror(w->src) || got != size) {
                st = ZUAR_E_READ;
            }
            break;
        }
        if ((uint64_t)n > size - got) {
            st = ZUAR_E_READ; /* the file grew since it was measured */
            break;
        }
        got += n;
        st = put(w, w->buf, n);
        w->since += n;
        if (w->tick != NULL && w->since >= ((uint64_t)1 << 23)) {
            w->since = 0;
            w->tick(w->tick_ctx);
        }
    }
    closed = fclose(w->src);
    w->src = NULL;
    if (st == ZUAR_OK && closed != 0) {
        st = ZUAR_E_READ;
    }
    if (st == ZUAR_OK && size % BLOCK != 0) {
        memset(w->buf, 0, BLOCK);
        st = put(w, w->buf, BLOCK - (size_t)(size % BLOCK));
    }
    return st;
}

zuar_status zuar_tarw_finish(zuar_tarw *w)
{
    zuar_status st;
    int closed;

    if (w == NULL || w->out == NULL) {
        return ZUAR_E_ARG;
    }
    memset(w->buf, 0, 2 * BLOCK);
    st = put(w, w->buf, 2 * BLOCK);
    closed = fclose(w->out);
    w->out = NULL;
    if (st == ZUAR_OK && closed != 0) {
        st = ZUAR_E_WRITE;
    }
    return st;
}

void zuar_tarw_close(zuar_tarw *w)
{
    if (w == NULL) {
        return;
    }
    if (w->src != NULL) {
        fclose(w->src);
    }
    if (w->out != NULL) {
        fclose(w->out);
    }
    free(w->buf);
    free(w->hdr);
    free(w);
}
