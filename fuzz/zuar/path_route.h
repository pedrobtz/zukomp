/* The path route of the fuzz harnesses (zuarchive#61). Each reader opens an
 * archive from memory or from a path, and the path route has code of its
 * own: sizes from the file, reads at an offset that may come up short, a
 * compressed tar's head read from the file. fuzz/zuar/zip.c, tar.c and
 * cfb.c write about half their inputs (route_wanted()) to a file, open
 * them by path as well, and require the same status, the same listing
 * and the same bytes from every member as the memory route gives: a
 * differential oracle, not only "no crash". Included by each harness; no R. */
#ifndef ZUAR_FUZZ_PATH_ROUTE_H
#define ZUAR_FUZZ_PATH_ROUTE_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* Writes data to this process's file and returns its path, or NULL when
 * it cannot be written (the input then skips the path route). */
static const char *route_file(const uint8_t *data, size_t size)
{
    static char path[1024];
    FILE *f;
    if (path[0] == '\0') {
        const char *dir = getenv("TMPDIR");
        snprintf(path, sizeof path, "%s/zuar-fuzz-route-%ld.bin",
                 dir != NULL && dir[0] != '\0' ? dir : "/tmp",
                 (long)getpid());
    }
    f = fopen(path, "wb");
    if (f == NULL) {
        return NULL;
    }
    if (size > 0 && fwrite(data, 1, size, f) != size) {
        fclose(f);
        return NULL;
    }
    if (fclose(f) != 0) {
        return NULL;
    }
    return path;
}

/* Whether an input takes the path route as well: about half of them,
 * those whose bytes sum to an odd number (a first byte would not do: a
 * Compound File's is its magic number, always even), and every input the
 * replay driver is given. */
static int route_wanted(const uint8_t *data, size_t size)
{
    unsigned sum = 0;
    size_t i;
#ifdef ZUAR_FUZZ_MAIN
    (void)data;
    return size > 0;
#endif
    for (i = 0; i < size; i++) {
        sum += data[i];
    }
    return (sum & 1u) != 0;
}

/* The bytes a stream hands over, as a count and a 64-bit FNV-1a hash. */
typedef struct {
    uint64_t n;
    uint64_t h;
} route_digest;

static void route_digest_init(route_digest *d)
{
    d->n = 0;
    d->h = 0xcbf29ce484222325u;
}

static int route_sink(void *ctx, const unsigned char *buf, size_t n)
{
    route_digest *d = (route_digest *)ctx;
    size_t i;
    for (i = 0; i < n; i++) {
        d->h = (d->h ^ buf[i]) * 0x100000001b3u;
    }
    d->n += n;
    return 0;
}

/* Two doubles the same, NaN included. */
static int route_same_double(double a, double b)
{
    return a == b || (a != a && b != b);
}

#endif
