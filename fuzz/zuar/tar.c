/* libFuzzer harness for the tar reader (src/core/zuar_tar.c, roadmap
 * Stage 5), with no R in the loop. .github/workflows/fuzz.yaml builds it
 * as
 *
 *   clang <cflags> -fsanitize=fuzzer,address,undefined \
 *     tools/fuzz/tar.c src/core/zuar_tar.c src/core/zuar_tarw.c \
 *     -o fuzz-target
 *
 * Every input is opened as a tar in memory, and every member is read
 * three times: whole, and in two chunkings. The oracle goes beyond "no
 * crash":
 *
 *   - every status is one the reader documents for its step;
 *   - an archive that opens respects the limits it was opened under, and
 *     opening it again under max_entries one below its count is refused
 *     with ZUAR_E_LIMIT_ENTRIES (and at its count, read the same), and
 *     likewise max_total one below the sum of its members' sizes;
 *   - each name is well-formed UTF-8 without NUL (possibly empty), within
 *     max_name; a link target likewise (or empty); a member that is not a
 *     file has size 0; a file's data lies inside the input;
 *   - zuar_tar_find() finds each member by its own name, or reports a
 *     duplicate exactly when another member has the same name;
 *   - a member that reads hands over exactly its size, and those bytes are
 *     the input's at its data offset (a stored member is its bytes); a
 *     sparse or "other" member is refused with ZUAR_E_UNSUPPORTED before
 *     a byte, and a member past max_member with ZUAR_E_LIMIT_MEMBER;
 *   - the three readings agree, and a fixed chunking hands over pieces of
 *     exactly that size but the last;
 *   - the writer round trip: every readable file member written again by
 *     zuar_tarw_header() (the writer's header code) with its data, and the
 *     new archive read back, gives the same names, sizes, whole-second
 *     times and bytes.
 *
 * A broken property calls __builtin_trap(), which libFuzzer reports as a
 * crash with the input that caused it.
 *
 * Locally, without libFuzzer (Apple's clang has none), the same file builds
 * a replay driver: -DZUAR_FUZZ_MAIN reads each file named on the command
 * line. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "zuar_tar.h"
#include "zuar_tarw.h"

#ifdef ZUAR_FUZZ_MAIN
static const char *current_input = "";
#define REQUIRE(cond)                                                   \
    do {                                                                \
        if (!(cond)) {                                                  \
            fprintf(stderr, "%s: line %d: %s\n", current_input, __LINE__, \
                    #cond);                                             \
            __builtin_trap();                                           \
        }                                                               \
    } while (0)
#else
#define REQUIRE(cond)         \
    do {                      \
        if (!(cond)) {        \
            __builtin_trap(); \
        }                     \
    } while (0)
#endif

/* Limits small enough that one input stays fast and inside libFuzzer's
 * memory budget, and that inputs reach each refusal. */
static const zuar_limits LIMITS = {
    1000,    /* max_entries */
    1 << 20, /* max_member */
    1 << 22, /* max_total: the sum of the members' sizes */
    1000,    /* max_ratio: no tar member is compressed */
    4096     /* max_name: bytes of a name */
};

typedef struct {
    unsigned char *buf;
    size_t n, cap;
    uint64_t pieces;
    uint64_t short_pieces; /* pieces smaller than the chunk */
    size_t chunk;
} take;

static int take_sink(void *ctx, const unsigned char *buf, size_t n)
{
    take *t = (take *)ctx;
    REQUIRE(n > 0);
    if (t->n + n > t->cap) {
        size_t cap = t->cap ? t->cap : 256;
        unsigned char *p;
        while (cap < t->n + n) {
            cap *= 2;
        }
        p = (unsigned char *)realloc(t->buf, cap);
        REQUIRE(p != NULL);
        t->buf = p;
        t->cap = cap;
    }
    memcpy(t->buf + t->n, buf, n);
    t->n += n;
    t->pieces++;
    if (t->chunk > 0) {
        REQUIRE(t->short_pieces == 0);
        REQUIRE(n <= t->chunk);
        if (n < t->chunk) {
            t->short_pieces++;
        }
    }
    return 0;
}

static int utf8_ok(const unsigned char *s, size_t n)
{
    size_t i = 0;
    while (i < n) {
        unsigned char c = s[i];
        size_t k;
        uint32_t cp;
        if (c < 0x80) {
            i++;
            continue;
        } else if (c >= 0xC2 && c <= 0xDF) {
            k = 1;
            cp = c & 0x1F;
        } else if (c >= 0xE0 && c <= 0xEF) {
            k = 2;
            cp = c & 0x0F;
        } else if (c >= 0xF0 && c <= 0xF4) {
            k = 3;
            cp = c & 0x07;
        } else {
            return 0;
        }
        if (n - i <= k) {
            return 0;
        }
        for (size_t j = 1; j <= k; j++) {
            if ((s[i + j] & 0xC0) != 0x80) {
                return 0;
            }
            cp = (cp << 6) | (s[i + j] & 0x3F);
        }
        if ((k == 2 && cp < 0x800) || (k == 3 && cp < 0x10000) ||
            cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
            return 0;
        }
        i += k + 1;
    }
    return 1;
}

static int same_name(const zuar_tar_entry *a, const zuar_tar_entry *b)
{
    return a->name_len == b->name_len &&
           memcmp(a->name, b->name, a->name_len) == 0;
}

/* Reads member i three ways; returns 1 with *out (malloc'd, the caller
 * frees) holding its bytes when it reads. */
static int read_member(zuar_tar *t, size_t i, const uint8_t *data,
                       unsigned char **out)
{
    static const size_t chunks[3] = {0, 1, 61};
    const zuar_tar_entry *e = zuar_tar_entry_at(t, i);
    take tk[3];
    zuar_status st[3];
    uint64_t delivered[3];
    zuar_status check = zuar_tar_check(t, i);
    int k;

    *out = NULL;
    if (e->sparse || e->type == ZUAR_TYPE_OTHER) {
        REQUIRE(check == ZUAR_E_UNSUPPORTED);
        return 0;
    }
    if ((double)e->size > LIMITS.max_member) {
        REQUIRE(check == ZUAR_E_LIMIT_MEMBER);
        return 0;
    }
    REQUIRE(check == ZUAR_OK);
    memset(tk, 0, sizeof tk);
    for (k = 0; k < 3; k++) {
        tk[k].chunk = chunks[k];
        st[k] = zuar_tar_stream(t, i, chunks[k], take_sink, &tk[k],
                                &delivered[k]);
        /* In memory nothing can fail once the walk accepted the member. */
        REQUIRE(st[k] == ZUAR_OK);
        REQUIRE(delivered[k] == tk[k].n && delivered[k] == e->size);
        if (k > 0) {
            REQUIRE(tk[k].n == tk[0].n);
            REQUIRE(tk[k].n == 0 || memcmp(tk[k].buf, tk[0].buf, tk[k].n) == 0);
        }
    }
    if (e->size > 0) {
        REQUIRE(e->type == ZUAR_TYPE_FILE);
        REQUIRE(memcmp(tk[0].buf, data + e->data_ofs, e->size) == 0);
        REQUIRE(tk[1].pieces == e->size);
        REQUIRE(tk[2].pieces == (e->size + 60) / 61);
    }
    free(tk[1].buf);
    free(tk[2].buf);
    *out = tk[0].buf;
    return 1;
}

/* The archive opened again under one limit lowered to `at`: the same
 * members at it, refused with `refused` one below. */
static void straddle(const uint8_t *data, size_t size, int which, double at,
                     zuar_status refused, size_t count)
{
    zuar_limits lim = LIMITS;
    zuar_tar *t = NULL;
    double *field = which == 0 ? &lim.max_entries : &lim.max_total;

    *field = at;
    REQUIRE(zuar_tar_open(&t, data, size, NULL, &lim) == ZUAR_OK);
    REQUIRE(zuar_tar_count(t) == count);
    zuar_tar_close(t);
    if (at < 1) {
        return;
    }
    *field = at - 1;
    t = NULL;
    REQUIRE(zuar_tar_open(&t, data, size, NULL, &lim) == refused);
    REQUIRE(t == NULL);
}

typedef struct {
    unsigned char *buf;
    size_t n, cap;
} grow;

static void put(grow *g, const unsigned char *b, size_t n)
{
    if (g->n + n > g->cap) {
        size_t cap = g->cap ? g->cap : 4096;
        unsigned char *p;
        while (cap < g->n + n) {
            cap *= 2;
        }
        p = (unsigned char *)realloc(g->buf, cap);
        REQUIRE(p != NULL);
        g->buf = p;
        g->cap = cap;
    }
    if (n > 0) {
        memcpy(g->buf + g->n, b, n);
    }
    g->n += n;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    static unsigned char header[ZUAR_TARW_HEADER_MAX];
    static const unsigned char zeros[1024];
    zuar_tar *t = NULL;
    zuar_tar *back = NULL;
    zuar_status st = zuar_tar_open(&t, data, size, NULL, &LIMITS);
    size_t n, kept = 0;
    double total = 0;
    grow g = {NULL, 0, 0};
    unsigned char **bytes;
    size_t *which;

    if (st != ZUAR_OK) {
        REQUIRE(t == NULL);
        REQUIRE(st == ZUAR_E_MALFORMED || st == ZUAR_E_NAME ||
                st == ZUAR_E_COMPRESSED || st == ZUAR_E_LIMIT_ENTRIES ||
                st == ZUAR_E_LIMIT_NAME || st == ZUAR_E_LIMIT_TOTAL ||
                st == ZUAR_E_NOMEM);
        return 0;
    }
    REQUIRE(t != NULL);
    n = zuar_tar_count(t);
    REQUIRE((double)n <= LIMITS.max_entries);
    REQUIRE(zuar_tar_entry_at(t, n) == NULL);
    bytes = (unsigned char **)calloc(n + 1, sizeof *bytes);
    which = (size_t *)calloc(n + 1, sizeof *which);
    REQUIRE(bytes != NULL && which != NULL);

    for (size_t i = 0; i < n; i++) {
        const zuar_tar_entry *e = zuar_tar_entry_at(t, i);
        size_t same = 0, idx = (size_t)-1;
        zuar_status found;

        /* A header whose name field is empty is a member with an empty
         * name, as in Go: listed, never found by name, refused on
         * extraction. */
        REQUIRE(e->name != NULL);
        REQUIRE(e->name[e->name_len] == '\0');
        REQUIRE(memchr(e->name, '\0', e->name_len) == NULL);
        REQUIRE(utf8_ok((const unsigned char *)e->name, e->name_len));
        REQUIRE((double)e->name_len <= LIMITS.max_name);
        REQUIRE(e->link != NULL && e->link[e->link_len] == '\0');
        REQUIRE(memchr(e->link, '\0', e->link_len) == NULL);
        REQUIRE(utf8_ok((const unsigned char *)e->link, e->link_len));
        REQUIRE(e->type == ZUAR_TYPE_FILE || e->type == ZUAR_TYPE_DIR ||
                e->type == ZUAR_TYPE_SYMLINK ||
                e->type == ZUAR_TYPE_HARDLINK || e->type == ZUAR_TYPE_OTHER);
        REQUIRE(e->type == ZUAR_TYPE_FILE || e->type == ZUAR_TYPE_OTHER ||
                e->size == 0);
        REQUIRE(e->data_ofs <= size && e->stored <= size - e->data_ofs);
        REQUIRE(e->sparse || e->type != ZUAR_TYPE_FILE ||
                e->stored == e->size);
        REQUIRE(isfinite(e->mtime));
        total += (double)e->size;
        for (size_t j = 0; j < n; j++) {
            same += same_name(e, zuar_tar_entry_at(t, j));
        }
        found = zuar_tar_find(t, e->name, e->name_len, &idx);
        if (same == 1) {
            REQUIRE(found == ZUAR_OK && idx == i);
        } else {
            REQUIRE(found == ZUAR_E_DUPLICATE);
        }
        if (read_member(t, i, data, &bytes[kept]) &&
            e->type == ZUAR_TYPE_FILE && e->name_len > 0 &&
            e->name_len <= ZUAR_TAR_NAME_MAX) {
            which[kept++] = i;
        } else {
            free(bytes[kept]);
            bytes[kept] = NULL;
        }
    }
    REQUIRE(total <= LIMITS.max_total);

    /* The writer round trip, in memory. */
    for (size_t k = 0; k < kept; k++) {
        const zuar_tar_entry *e = zuar_tar_entry_at(t, which[k]);
        double when = e->mtime >= 0 && e->mtime <= ZUAR_TARW_MAX_TIME
                          ? e->mtime
                          : 0;
        size_t len = 0;
        REQUIRE(zuar_tarw_header(header, sizeof header, &len, e->name,
                                 e->name_len, e->size, when) == ZUAR_OK);
        REQUIRE(len % ZUAR_TAR_BLOCK == 0);
        put(&g, header, len);
        put(&g, bytes[k], (size_t)e->size);
        put(&g, zeros, (ZUAR_TAR_BLOCK - e->size % ZUAR_TAR_BLOCK) %
                           ZUAR_TAR_BLOCK);
    }
    put(&g, zeros, sizeof zeros);
    {
        zuar_limits roomy = LIMITS;
        roomy.max_name = ZUAR_TAR_NAME_MAX;
        REQUIRE(zuar_tar_open(&back, g.buf, g.n, NULL, &roomy) == ZUAR_OK);
    }
    REQUIRE(zuar_tar_count(back) == kept);
    for (size_t k = 0; k < kept; k++) {
        const zuar_tar_entry *e = zuar_tar_entry_at(t, which[k]);
        const zuar_tar_entry *b = zuar_tar_entry_at(back, k);
        double when = e->mtime >= 0 && e->mtime <= ZUAR_TARW_MAX_TIME
                          ? floor(e->mtime)
                          : 0;
        REQUIRE(same_name(e, b));
        REQUIRE(b->type == ZUAR_TYPE_FILE && !b->sparse);
        REQUIRE(b->size == e->size && b->mtime == when);
        REQUIRE(b->data_ofs + b->size <= g.n);
        REQUIRE(b->size == 0 ||
                memcmp(g.buf + b->data_ofs, bytes[k], (size_t)b->size) == 0);
    }
    zuar_tar_close(back);
    for (size_t k = 0; k < kept; k++) {
        free(bytes[k]);
    }
    free(bytes);
    free(which);
    free(g.buf);
    zuar_tar_close(t);

    straddle(data, size, 0, (double)n, ZUAR_E_LIMIT_ENTRIES, n);
    if (total >= 1) {
        straddle(data, size, 1, total, ZUAR_E_LIMIT_TOTAL, n);
    }
    return 0;
}

#ifdef ZUAR_FUZZ_MAIN
int main(int argc, char **argv)
{
    int i;
    for (i = 1; i < argc; i++) {
        FILE *f = fopen(argv[i], "rb");
        unsigned char *buf;
        long n;
        current_input = argv[i];
        if (f == NULL) {
            continue;
        }
        fseek(f, 0, SEEK_END);
        n = ftell(f);
        fseek(f, 0, SEEK_SET);
        buf = (unsigned char *)malloc(n > 0 ? (size_t)n : 1);
        if (buf != NULL && fread(buf, 1, (size_t)n, f) == (size_t)n) {
            LLVMFuzzerTestOneInput(buf, (size_t)n);
        }
        free(buf);
        fclose(f);
    }
    printf("replayed %d inputs\n", argc - 1);
    return 0;
}
#endif
