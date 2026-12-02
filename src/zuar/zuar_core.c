/* See zuar_core.h. No R headers: this file builds into ctest/ as it is. */
#include "zuar_core.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const unsigned char zip_local[4] = {0x50, 0x4b, 0x03, 0x04};
static const unsigned char zip_eocd[4] = {0x50, 0x4b, 0x05, 0x06};
static const unsigned char cfb_sig[8] = {0xd0, 0xcf, 0x11, 0xe0,
                                         0xa1, 0xb1, 0x1a, 0xe1};
static const unsigned char tar_posix[6] = {'u', 's', 't', 'a', 'r', 0};
static const unsigned char tar_gnu[8] = {'u', 's', 't', 'a',
                                         'r', ' ', ' ', 0};

static int has_at(const unsigned char *buf, size_t len, size_t offset,
                  const unsigned char *magic, size_t n)
{
    return len >= offset && len - offset >= n &&
           memcmp(buf + offset, magic, n) == 0;
}

zuar_format zuar_detect(const unsigned char *buf, size_t len)
{
    if (buf == NULL) {
        return ZUAR_FORMAT_NONE;
    }
    if (has_at(buf, len, 0, zip_local, sizeof zip_local) ||
        has_at(buf, len, 0, zip_eocd, sizeof zip_eocd)) {
        return ZUAR_FORMAT_ZIP;
    }
    if (has_at(buf, len, 0, cfb_sig, sizeof cfb_sig)) {
        return ZUAR_FORMAT_CFB;
    }
    if (has_at(buf, len, ZUAR_TAR_MAGIC_OFFSET, tar_posix, sizeof tar_posix) ||
        has_at(buf, len, ZUAR_TAR_MAGIC_OFFSET, tar_gnu, sizeof tar_gnu)) {
        return ZUAR_FORMAT_TAR;
    }
    return ZUAR_FORMAT_NONE;
}

const char *zuar_format_name(zuar_format format)
{
    switch (format) {
    case ZUAR_FORMAT_ZIP:
        return "zip";
    case ZUAR_FORMAT_TAR:
        return "tar";
    case ZUAR_FORMAT_CFB:
        return "cfb";
    default:
        return NULL;
    }
}

zuar_status zuar_read_head(const char *path, unsigned char *buf, size_t cap,
                           size_t *got)
{
    FILE *f;
    size_t n;
    int failed;

    if (got != NULL) {
        *got = 0;
    }
    if (path == NULL || buf == NULL || got == NULL) {
        return ZUAR_E_ARG;
    }
    errno = 0;
    f = fopen(path, "rb");
    if (f == NULL) {
        /* fopen() allocates; a failed allocation is not a missing file. */
        return errno == ENOMEM ? ZUAR_E_NOMEM : ZUAR_E_OPEN;
    }
    n = fread(buf, 1, cap, f);
    failed = ferror(f);
    fclose(f);
    if (failed) {
        return ZUAR_E_READ;
    }
    *got = n;
    return ZUAR_OK;
}

/* 2^53: past it a double no longer holds every whole number. */
#define ZUAR_MAX_EXACT 9007199254740992.0
#define ZUAR_INT_MAX 2147483647.0

static int whole_in(double x, double lo, double hi)
{
    return isfinite(x) && x == floor(x) && x >= lo && x <= hi;
}

zuar_status zuar_limits_set(zuar_limits *out, const double *v, size_t n)
{
    if (out == NULL || v == NULL || n != ZUAR_N_LIMITS) {
        return ZUAR_E_ARG;
    }
    if (!whole_in(v[0], 1, ZUAR_INT_MAX) ||
        !whole_in(v[1], 1, ZUAR_MAX_EXACT) ||
        !whole_in(v[2], 1, ZUAR_MAX_EXACT) ||
        !(isfinite(v[3]) && v[3] >= 1 && v[3] <= ZUAR_INT_MAX) ||
        !whole_in(v[4], 1, ZUAR_INT_MAX)) {
        return ZUAR_E_ARG;
    }
    out->max_entries = v[0];
    out->max_member = v[1];
    out->max_total = v[2];
    out->max_ratio = v[3];
    out->max_name = v[4];
    return ZUAR_OK;
}

static int known_format(zuar_format f)
{
    return f == ZUAR_FORMAT_ZIP || f == ZUAR_FORMAT_TAR ||
           f == ZUAR_FORMAT_CFB;
}

zuar_handle *zuar_handle_new(zuar_source source, const char *path,
                             zuar_format format, zuar_format sniffed,
                             const zuar_limits *limits)
{
    zuar_handle *h;

    if (limits == NULL || !known_format(format) ||
        !(sniffed == ZUAR_FORMAT_NONE || sniffed == format)) {
        return NULL;
    }
    if (source == ZUAR_SRC_PATH ? path == NULL
                                : (source != ZUAR_SRC_MEM || path != NULL)) {
        return NULL;
    }
    h = calloc(1, sizeof *h);
    if (h == NULL) {
        return NULL;
    }
    if (source == ZUAR_SRC_PATH) {
        size_t n = strlen(path) + 1;
        h->path = malloc(n);
        if (h->path == NULL) {
            free(h);
            return NULL;
        }
        memcpy(h->path, path, n);
    }
    h->source = source;
    h->format = format;
    h->sniffed = sniffed;
    h->limits = *limits;
    return h;
}

void zuar_handle_free(zuar_handle *h)
{
    if (h == NULL) {
        return;
    }
    free(h->path);
    free(h);
}

zuar_status zuar_handle_check(const zuar_handle *h, const unsigned char *mem,
                              size_t len)
{
    unsigned char head[ZUAR_SNIFF_LEN];
    zuar_format now;

    if (h == NULL) {
        return ZUAR_E_CLOSED;
    }
    if (h->source == ZUAR_SRC_PATH) {
        size_t got = 0;
        zuar_status st = zuar_read_head(h->path, head, sizeof head, &got);
        if (st != ZUAR_OK) {
            return st;
        }
        now = zuar_detect(head, got);
    } else {
        if (mem == NULL && len > 0) {
            return ZUAR_E_ARG;
        }
        now = zuar_detect(mem, len);
    }
    return now == h->sniffed ? ZUAR_OK : ZUAR_E_CHANGED;
}
