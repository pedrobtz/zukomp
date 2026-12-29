/* libFuzzer harness for the ZIP reader (src/core/zuar_zip.c), with no R in
 * the loop. .github/workflows/fuzz.yaml builds it as
 *
 *   clang <cflags> -fsanitize=fuzzer,address,undefined \
 *     tools/fuzz/zip.c src/core/zuar_zip.c src/core/zuar_codec.c \
 *     -o fuzz-target
 *
 * with miniz compiled in from zukomp's source at the commit zuarchive
 * links (src/vendor/miniz), so the sanitizers see miniz's central
 * directory parsing as well as ours, and zukomp's codecs (the wrappers in
 * src/archive/ that make libzukomp.a, named in <cflags>) for method 93,
 * Zstandard, which zuar_codec.c reaches through zukomp_static_api().
 *
 * Every input is opened as an archive in memory, and every member that
 * passes zuar_zip_check() is streamed twice, in two chunkings. The oracle
 * goes beyond "no crash":
 *
 *   - every status is one the reader documents;
 *   - an archive that opens respects the limits it was opened under
 *     (entries, name bytes, the sum of declared sizes), and each entry's
 *     name is well-formed UTF-8 with no NUL, its type known, its member
 *     inside the bytes before the central directory;
 *   - zuar_zip_find() finds each entry by its own name, or reports a
 *     duplicate only when another entry has the same name;
 *   - a stream never hands over more than the declared size; one that
 *     succeeds hands over exactly the declared size, with a CRC-32
 *     computed here (bit by bit, not miniz's table) equal to the declared
 *     one; ZUAR_E_CRC comes only after every byte, with a CRC that
 *     differs;
 *   - the two chunkings deliver the same bytes and end with the same
 *     status, and the fixed chunking hands over pieces of exactly that
 *     size but the last;
 *   - the pull reader (zuar_zip_member_*, roadmap Stage 8), asked for
 *     pieces of sizes taken from the input's own bytes, ends with the
 *     push stream's status; on ZUAR_OK and ZUAR_E_CRC it hands over the
 *     push stream's bytes exactly, otherwise a prefix of them; a piece
 *     is short only at the end, and a call after the end or a failure
 *     returns the same again with nothing.
 *   - the path route (tools/fuzz/path_route.h, #61): about half the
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
#include "miniz.c"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "zuar_zip.h"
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
    1000,      /* max_entries */
    1 << 20,   /* max_member: decoded bytes */
    1 << 22,   /* max_total: declared decoded bytes, all members */
    1000,      /* max_ratio */
    256        /* max_name: stored bytes */
};

typedef struct {
    uint32_t crc;
    uint64_t n;
    uint64_t pieces;
    uint64_t short_pieces; /* pieces smaller than the chunk */
    size_t chunk;
    int short_then_more; /* a short piece followed by another piece */
    unsigned char *keep; /* when not NULL, the bytes, up to cap */
    uint64_t cap;
} tally;

static uint32_t crc_update(uint32_t crc, const unsigned char *p, size_t n)
{
    size_t i;
    int k;
    for (i = 0; i < n; i++) {
        crc ^= p[i];
        for (k = 0; k < 8; k++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return crc;
}

static int tally_sink(void *ctx, const unsigned char *buf, size_t n)
{
    tally *t = (tally *)ctx;
    REQUIRE(n > 0);
    if (t->short_pieces > 0) {
        t->short_then_more = 1;
    }
    if (t->chunk > 0) {
        REQUIRE(n <= t->chunk);
        if (n < t->chunk) {
            t->short_pieces++;
        }
    }
    t->crc = crc_update(t->crc, buf, n);
    if (t->keep != NULL) {
        REQUIRE(t->n + n <= t->cap);
        memcpy(t->keep + t->n, buf, n);
    }
    t->n += n;
    t->pieces++;
    return 0;
}

static int known_status(zuar_status s)
{
    switch (s) {
    case ZUAR_OK:
    case ZUAR_E_NOMEM:
    case ZUAR_E_MALFORMED:
    case ZUAR_E_ENCRYPTED:
    case ZUAR_E_UNSUPPORTED:
    case ZUAR_E_CRC:
    case ZUAR_E_NAME:
    case ZUAR_E_LIMIT_ENTRIES:
    case ZUAR_E_LIMIT_MEMBER:
    case ZUAR_E_LIMIT_TOTAL:
    case ZUAR_E_LIMIT_RATIO:
    case ZUAR_E_LIMIT_NAME:
        return 1;
    default:
        return 0;
    }
}

static zuar_status stream(zuar_zip *z, size_t i, size_t chunk, tally *t,
                          unsigned char *keep, uint64_t cap)
{
    uint64_t delivered = UINT64_MAX;
    zuar_status s;
    memset(t, 0, sizeof *t);
    t->keep = keep;
    t->cap = cap;
    t->crc = 0xFFFFFFFFu;
    t->chunk = chunk;
    s = zuar_zip_stream(z, i, chunk, tally_sink, t, &delivered);
    t->crc ^= 0xFFFFFFFFu;
    REQUIRE(known_status(s) && s != ZUAR_E_NAME);
    /* What the reader says it delivered is what the sink received. */
    REQUIRE(delivered == t->n);
    REQUIRE(!(chunk > 0 && t->short_then_more));
    return s;
}

/* The input, for the pull reader's piece sizes. */
static const uint8_t *fuzz_data;
static size_t fuzz_size;

/* Pulls member i in pieces whose sizes come from the input, and checks
 * it against the push stream's status s1 and bytes keep[0..kept). */
static void check_pull(zuar_zip *z, size_t i, zuar_status s1,
                       const unsigned char *keep, uint64_t kept)
{
    const zuar_zip_entry *e = zuar_zip_entry_at(z, i);
    zuar_zip_member *m = NULL;
    unsigned char *buf;
    uint64_t n = 0;
    size_t k = 0, got;
    int short_seen = 0;
    zuar_status s;

    s = zuar_zip_member_open(z, i, &m);
    REQUIRE(known_status(s));
    if (s != ZUAR_OK) {
        /* The push stream opens the member the same way. */
        REQUIRE(m == NULL && s == s1 && kept == 0);
        return;
    }
    buf = (unsigned char *)malloc(1u << 16);
    if (buf == NULL) {
        zuar_zip_member_free(m);
        return;
    }
    for (;;) {
        /* 1 to 256 bytes, or, for an odd byte, up to 255 * 256 + 1. */
        size_t b = fuzz_size > 0 ? fuzz_data[k++ % fuzz_size] : 0;
        size_t cap = 1 + ((b & 1u) ? b * 256u : b);
        got = 999;
        s = zuar_zip_member_read(m, buf, cap, &got);
        REQUIRE(known_status(s));
        if (s != ZUAR_OK) {
            REQUIRE(got == 0);
            break;
        }
        REQUIRE(got <= cap);
        if (got == 0) {
            break;
        }
        REQUIRE(!short_seen);
        short_seen = got < cap;
        REQUIRE(n + got <= e->size);
        REQUIRE(n + got <= kept || s1 != ZUAR_OK);
        if (n + got <= kept) {
            REQUIRE(memcmp(buf, keep + n, got) == 0);
        }
        n += got;
    }
    REQUIRE(s == s1);
    if (s == ZUAR_OK || s == ZUAR_E_CRC) {
        REQUIRE(n == e->size && n == kept);
    } else {
        REQUIRE(n <= kept);
    }
    /* After the end or a failure: the same again, with nothing. */
    got = 999;
    REQUIRE(zuar_zip_member_read(m, buf, 1, &got) == s && got == 0);
    free(buf);
    zuar_zip_member_free(m);
}

static void check_member(zuar_zip *z, size_t i)
{
    const zuar_zip_entry *e = zuar_zip_entry_at(z, i);
    zuar_status c = zuar_zip_check(z, i), s1, s2;
    tally a, b;
    unsigned char *keep;

    REQUIRE(known_status(c));
    if (c != ZUAR_OK) {
        REQUIRE(c != ZUAR_E_CRC && c != ZUAR_E_NAME);
        return;
    }
    REQUIRE(!e->encrypted);
    REQUIRE(e->method == 0 || e->method == 8 || e->method == 93);
    REQUIRE(e->size <= (uint64_t)LIMITS.max_member);

    keep = (unsigned char *)malloc(e->size > 0 ? (size_t)e->size : 1);
    if (keep == NULL) {
        return;
    }
    s1 = stream(z, i, 0, &a, keep, e->size);
    s2 = stream(z, i, 7, &b, NULL, 0);
    REQUIRE(a.n <= e->size && b.n <= e->size);
    if (s1 == ZUAR_OK) {
        REQUIRE(a.n == e->size && a.crc == e->crc);
    }
    if (s1 == ZUAR_E_CRC) {
        REQUIRE(a.n == e->size && a.crc != e->crc);
    }
    /* Chunking changes the pieces, never the outcome or the bytes. A
     * member that fails part-way stops a fixed chunking at its last whole
     * piece: what it handed over is the unchunked bytes' prefix, short of
     * them by less than a piece. */
    REQUIRE(s1 == s2);
    if (s1 == ZUAR_OK || s1 == ZUAR_E_CRC) {
        REQUIRE(a.n == b.n && a.crc == b.crc);
    } else {
        REQUIRE(b.n <= a.n && a.n - b.n < 7 && b.n % 7 == 0);
        REQUIRE(crc_update(0xFFFFFFFFu, keep, (size_t)b.n) ==
                (b.crc ^ 0xFFFFFFFFu));
    }
    check_pull(z, i, s1, keep, a.n);
    free(keep);
}

static void check_archive(zuar_zip *z)
{
    size_t n = zuar_zip_count(z), i, j, k;
    double total = 0;

    REQUIRE(n <= (size_t)LIMITS.max_entries);
    REQUIRE(zuar_zip_entry_at(z, n) == NULL);
    for (i = 0; i < n; i++) {
        const zuar_zip_entry *e = zuar_zip_entry_at(z, i);
        REQUIRE(e != NULL && e->name != NULL);
        REQUIRE(strlen(e->name) == e->name_len);
        REQUIRE(e->stored_len <= (size_t)LIMITS.max_name);
        REQUIRE(zuar_utf8_valid((const unsigned char *)e->name, e->name_len));
        REQUIRE(e->type == ZUAR_TYPE_FILE || e->type == ZUAR_TYPE_DIR ||
                e->type == ZUAR_TYPE_SYMLINK);
        REQUIRE(e->header_ofs < e->end_ofs);
        total += (double)e->size;

        if (zuar_zip_find(z, e->name, e->name_len, &k) == ZUAR_OK) {
            REQUIRE(k == i);
        } else {
            int other = 0;
            for (j = 0; j < n; j++) {
                const zuar_zip_entry *f = zuar_zip_entry_at(z, j);
                if (j != i && f->name_len == e->name_len &&
                    memcmp(f->name, e->name, e->name_len) == 0) {
                    other = 1;
                }
            }
            REQUIRE(other);
            REQUIRE(zuar_zip_find(z, e->name, e->name_len, &k) ==
                    ZUAR_E_DUPLICATE);
            continue;
        }
        check_member(z, i);
    }
    REQUIRE(total <= LIMITS.max_total);
}

/* The path route against the memory route (path_route.h). */
static void check_path_route(const uint8_t *data, size_t size)
{
    zuar_zip *m = NULL, *p = NULL;
    const char *path;
    zuar_status sm, sp;
    size_t n, i;

    if (!route_wanted(data, size) || (path = route_file(data, size)) == NULL) {
        return;
    }
    sm = zuar_zip_open(&m, data, size, NULL, &LIMITS);
    sp = zuar_zip_open(&p, NULL, 0, path, &LIMITS);
    REQUIRE(sm == sp);
    if (sm == ZUAR_OK) {
        n = zuar_zip_count(m);
        REQUIRE(zuar_zip_count(p) == n);
        for (i = 0; i < n; i++) {
            const zuar_zip_entry *a = zuar_zip_entry_at(m, i);
            const zuar_zip_entry *b = zuar_zip_entry_at(p, i);
            zuar_status c = zuar_zip_check(m, i);
            REQUIRE(a->name_len == b->name_len &&
                    memcmp(a->name, b->name, a->name_len) == 0);
            REQUIRE(a->size == b->size && a->compressed == b->compressed &&
                    a->header_ofs == b->header_ofs && a->crc == b->crc &&
                    a->method == b->method && a->type == b->type &&
                    route_same_double(a->mtime, b->mtime));
            REQUIRE(zuar_zip_check(p, i) == c);
            if (c == ZUAR_OK) {
                route_digest da, db;
                uint64_t ga = 0, gb = 0;
                route_digest_init(&da);
                route_digest_init(&db);
                REQUIRE(zuar_zip_stream(m, i, 0, route_sink, &da, &ga) ==
                        zuar_zip_stream(p, i, 0, route_sink, &db, &gb));
                REQUIRE(ga == gb && da.n == db.n && da.h == db.h);
            }
        }
    }
    zuar_zip_close(m);
    zuar_zip_close(p);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{

    check_path_route(data, size);
    zuar_zip *z = NULL;
    zuar_status s = zuar_zip_open(&z, data, size, NULL, &LIMITS);

    fuzz_data = data;
    fuzz_size = size;
    REQUIRE(known_status(s) && s != ZUAR_E_CRC);
    REQUIRE((s == ZUAR_OK) == (z != NULL));
    if (z != NULL) {
        check_archive(z);
        zuar_zip_close(z);
    }
    return 0;
}

#ifdef ZUAR_FUZZ_MAIN
int main(int argc, char **argv)
{
    int i;
    for (i = 1; i < argc; i++) {
        FILE *f = fopen(argv[i], "rb");
        current_input = argv[i];
        unsigned char *buf;
        long n;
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
