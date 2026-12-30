/* libFuzzer harness for the Compound File reader (src/zuar/zuar_cfb.c),
 * with no R in the loop; the successor of zuxlsx's fuzz/zuar/ole2_fuzz.c
 * (pedrobtz/zuxlsx@ffcb83d), which drove the same reader through its
 * root-only API. .github/workflows/fuzz.yaml builds it as
 *
 *   clang <cflags> -fsanitize=fuzzer,address,undefined \
 *     fuzz/zuar/cfb.c src/zuar/zuar_cfb.c -o fuzz-target
 *
 * Every input is opened as a Compound File in memory, and every stream is
 * read three times: whole, and in two chunkings. The oracle goes beyond
 * "no crash":
 *
 *   - every status is one the reader documents for its step;
 *   - a file that opens respects the limits it was opened under, and
 *     opening it again under max_entries one below its count is refused
 *     with ZUAR_E_LIMIT_ENTRIES (and at its count, read the same), and
 *     likewise max_total one below the declared bytes of all its streams;
 *   - each entry's path is the root's name and then one component per
 *     storage, "/"-joined, with no NUL, no empty component and no
 *     component of more than 31 UTF-16 code units, well-formed UTF-8; a
 *     storage has size 0;
 *   - zuar_cfb_find() finds each entry by its own path, or reports a
 *     duplicate only when another path is the same with ASCII letters
 *     upper-cased;
 *   - a stream that succeeds hands over exactly its declared size; one
 *     that fails hands over nothing (the whole chain is checked before the
 *     first byte, and memory has no read errors), with ZUAR_E_MALFORMED;
 *   - the three readings agree on the status and the bytes, and a fixed
 *     chunking hands over pieces of exactly that size but the last.
 *   - the path route (fuzz/zuar/path_route.h, zuarchive#61): about half the
 *     inputs, and every replayed one, are also written to a file and
 *     opened by path, which must give the memory route's status,
 *     listing, checks and streamed bytes;
 *
 * A broken property calls __builtin_trap(), which libFuzzer reports as a
 * crash with the input that caused it.
 *
 * Locally, without libFuzzer (Apple's clang has none), the same file builds
 * a replay driver: -DZUAR_FUZZ_MAIN reads each file named on the command
 * line. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "zuar_cfb.h"
#include "path_route.h"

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
    1 << 22, /* max_total: declared bytes of all streams */
    1000,    /* max_ratio: no Compound File stream is compressed */
    256      /* max_name: bytes of a path */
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
        /* Only the last piece may be short, so no piece follows one. */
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

/* The path's shape: root, then components, none empty, none longer than
 * 31 code units (93 bytes of UTF-8 at most). */
static void check_path(const zuar_cfb_entry *e, const char *root,
                       size_t root_len)
{
    size_t i, start;

    REQUIRE(e->name != NULL && e->name_len > root_len + 1);
    REQUIRE(e->name[e->name_len] == '\0');
    REQUIRE(memchr(e->name, '\0', e->name_len) == NULL);
    REQUIRE(memcmp(e->name, root, root_len) == 0 && e->name[root_len] == '/');
    REQUIRE(utf8_ok((const unsigned char *)e->name, e->name_len));
    REQUIRE((double)e->name_len <= LIMITS.max_name);
    start = root_len + 1;
    for (i = start; i <= e->name_len; i++) {
        if (i == e->name_len || e->name[i] == '/') {
            REQUIRE(i > start && i - start <= 93);
            start = i + 1;
        }
    }
}

static int folded_equal(const zuar_cfb_entry *a, const zuar_cfb_entry *b)
{
    if (a->name_len != b->name_len) {
        return 0;
    }
    for (size_t i = 0; i < a->name_len; i++) {
        int x = (unsigned char)a->name[i], y = (unsigned char)b->name[i];
        if (x >= 'a' && x <= 'z') x -= 32;
        if (y >= 'a' && y <= 'z') y -= 32;
        if (x != y) {
            return 0;
        }
    }
    return 1;
}

static void read_entry(zuar_cfb *c, size_t i)
{
    static const size_t chunks[3] = {0, 1, 61};
    const zuar_cfb_entry *e = zuar_cfb_entry_at(c, i);
    take t[3];
    zuar_status st[3];
    uint64_t delivered[3];
    int k;

    if (zuar_cfb_check(c, i) != ZUAR_OK) {
        REQUIRE((double)e->size > LIMITS.max_member);
        return;
    }
    REQUIRE((double)e->size <= LIMITS.max_member);
    memset(t, 0, sizeof t);
    for (k = 0; k < 3; k++) {
        t[k].chunk = chunks[k];
        st[k] = zuar_cfb_stream(c, i, chunks[k], take_sink, &t[k],
                                &delivered[k]);
        REQUIRE(delivered[k] == t[k].n);
        if (st[k] == ZUAR_OK) {
            REQUIRE(delivered[k] == e->size);
        } else {
            REQUIRE(st[k] == ZUAR_E_MALFORMED);
            REQUIRE(delivered[k] == 0);
        }
        if (k > 0) {
            REQUIRE(st[k] == st[0] && t[k].n == t[0].n);
            REQUIRE(t[k].n == 0 || memcmp(t[k].buf, t[0].buf, t[k].n) == 0);
        }
    }
    if (st[1] == ZUAR_OK) {
        REQUIRE(t[1].pieces == e->size); /* chunk 1: one byte a piece */
        REQUIRE(t[2].pieces == (e->size + 60) / 61);
    }
    for (k = 0; k < 3; k++) {
        free(t[k].buf);
    }
}

/* The file opened again under one limit lowered to `at`: refused with
 * `refused` below the value the file needs, and the same entries at it. */
static void straddle(const uint8_t *data, size_t size, int which, double at,
                     zuar_status refused, size_t count)
{
    zuar_limits lim = LIMITS;
    zuar_cfb *c = NULL;
    double *field = which == 0 ? &lim.max_entries : &lim.max_total;

    *field = at;
    REQUIRE(zuar_cfb_open(&c, data, size, NULL, &lim) == ZUAR_OK);
    REQUIRE(zuar_cfb_count(c) == count);
    zuar_cfb_close(c);
    if (at < 1) {
        return;
    }
    *field = at - 1;
    c = NULL;
    REQUIRE(zuar_cfb_open(&c, data, size, NULL, &lim) == refused);
    REQUIRE(c == NULL);
}

/* The path route against the memory route (path_route.h). */
static void check_path_route(const uint8_t *data, size_t size)
{
    zuar_cfb *m = NULL, *p = NULL;
    const char *path;
    zuar_status sm, sp;
    size_t n, i;

    if (!route_wanted(data, size) || (path = route_file(data, size)) == NULL) {
        return;
    }
    sm = zuar_cfb_open(&m, data, size, NULL, &LIMITS);
    sp = zuar_cfb_open(&p, NULL, 0, path, &LIMITS);
    REQUIRE(sm == sp);
    if (sm == ZUAR_OK) {
        n = zuar_cfb_count(m);
        REQUIRE(zuar_cfb_count(p) == n);
        for (i = 0; i < n; i++) {
            const zuar_cfb_entry *a = zuar_cfb_entry_at(m, i);
            const zuar_cfb_entry *b = zuar_cfb_entry_at(p, i);
            zuar_status c = zuar_cfb_check(m, i);
            REQUIRE(a->name_len == b->name_len &&
                    memcmp(a->name, b->name, a->name_len) == 0);
            REQUIRE(a->size == b->size && a->type == b->type &&
                    a->start == b->start && a->has_mtime == b->has_mtime &&
                    route_same_double(a->mtime, b->mtime));
            REQUIRE(zuar_cfb_check(p, i) == c);
            if (c == ZUAR_OK) {
                route_digest da, db;
                uint64_t ga = 0, gb = 0;
                route_digest_init(&da);
                route_digest_init(&db);
                REQUIRE(zuar_cfb_stream(m, i, 0, route_sink, &da, &ga) ==
                        zuar_cfb_stream(p, i, 0, route_sink, &db, &gb));
                REQUIRE(ga == gb && da.n == db.n && da.h == db.h);
            }
        }
    }
    zuar_cfb_close(m);
    zuar_cfb_close(p);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    zuar_cfb *c = NULL;
    zuar_status st = zuar_cfb_open(&c, data, size, NULL, &LIMITS);
    size_t n, root_len = 0, idx;
    const char *root = NULL;
    double total = 0;

    check_path_route(data, size);

    if (st != ZUAR_OK) {
        REQUIRE(c == NULL);
        REQUIRE(st == ZUAR_E_MALFORMED || st == ZUAR_E_NAME ||
                st == ZUAR_E_LIMIT_ENTRIES || st == ZUAR_E_LIMIT_NAME ||
                st == ZUAR_E_LIMIT_TOTAL || st == ZUAR_E_NOMEM);
        return 0;
    }
    REQUIRE(c != NULL);
    REQUIRE(zuar_cfb_version(c) == 3 || zuar_cfb_version(c) == 4);
    n = zuar_cfb_count(c);
    REQUIRE((double)n <= LIMITS.max_entries);
    REQUIRE(zuar_cfb_entry_at(c, n) == NULL);
    if (n > 0) {
        const zuar_cfb_entry *e = zuar_cfb_entry_at(c, 0);
        root = e->name;
        root_len = (size_t)((const char *)memchr(e->name, '/', e->name_len) -
                            e->name);
    }
    for (size_t i = 0; i < n; i++) {
        const zuar_cfb_entry *e = zuar_cfb_entry_at(c, i);
        size_t folded = 0;
        zuar_status found;

        check_path(e, root, root_len);
        REQUIRE(e->type == ZUAR_TYPE_FILE || e->type == ZUAR_TYPE_DIR);
        REQUIRE(e->type == ZUAR_TYPE_FILE || e->size == 0);
        REQUIRE(e->size <= (uint64_t)size);
        total += (double)e->size;
        for (size_t j = 0; j < n; j++) {
            folded += folded_equal(e, zuar_cfb_entry_at(c, j));
        }
        idx = (size_t)-1;
        found = zuar_cfb_find(c, e->name, e->name_len, &idx);
        if (folded == 1) {
            REQUIRE(found == ZUAR_OK && idx == i);
        } else {
            REQUIRE(found == ZUAR_E_DUPLICATE);
        }
        read_entry(c, i);
    }
    REQUIRE(total <= LIMITS.max_total);
    zuar_cfb_close(c);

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
