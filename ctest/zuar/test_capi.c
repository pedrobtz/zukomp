/* C tests of the C interface (inst/include/zuarchive.h, roadmap Stage 7):
 * its refusals and the lifecycle of an archive, with no R. It includes
 * zuarchive.h alone, as a consumer does. The oracles are the header's own
 * statements: each refusal's documented status, close's documented
 * effect, and the bytes of fixtures whose members are known (written out
 * here, from tests/testthat/fixtures-archive/PROVENANCE). Exit status 0
 * when every check passes. Run from ctest/zuar/ (make -C ctest/zuar), so the
 * fixtures are at ../../tests/testthat/fixtures-archive; the mutation build
 * (ctest/zuar/mutation_main.c) runs elsewhere and passes their absolute path
 * as ZUAR_FIXTURES. */
#if !defined(_WIN32)
/* fork() and waitpid(), for test_fork(). */
#define _POSIX_C_SOURCE 200809L
#endif

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(_WIN32)
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <zuarchive.h>

static int failures = 0;
static int checks = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        checks++;                                                            \
        if (!(cond)) {                                                       \
            failures++;                                                      \
            fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, \
                    #cond);                                                  \
        }                                                                    \
    } while (0)

#if defined(ZUAR_FIXTURES)
#define FIXTURES ZUAR_FIXTURES
#else
#define FIXTURES "../../tests/testthat/fixtures-archive/"
#endif
#define ZIP_ONE FIXTURES "zip-one.zip" /* hello.txt, HELLO_ZIP */
#define CFB_V3 FIXTURES "cfb/v3-tree.cfb"
#define TAR_USTAR FIXTURES "tar-ustar.tar" /* hello.txt, as ZIP_ONE */
#define ZIP_WINDOW FIXTURES "zip-window.zip" /* window.txt, 144000 */
#define ZIP_BAD_CRC FIXTURES "hostile/bad-crc.zip"        /* a.txt, 26 */
#define ZIP_CUT FIXTURES "hostile/truncated-deflate.zip"  /* cut.txt */
#define ZIP_ZSTD FIXTURES "codecs/zstd.zip" /* text.txt 8100, random.bin */
#define ZIP_ZSTD_STORED FIXTURES "codecs/zstd-stored.zip" /* the same */
#define TAR_GZ FIXTURES "codecs/gnu.tar.gz" /* tree/data.bin 1500 */
#define CFB_BIG "Root Entry/WordDocument" /* 10000 bytes, in CFB_V3 */
#define CFB_OTHER "Root Entry/ObjectPool/_1234/Contents" /* 5000 */

static const char HELLO_ZIP[] = "zuarchive fixture\n";

static unsigned char *slurp(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    unsigned char *buf = NULL;
    long size;

    *n = 0;
    if (f == NULL) {
        return NULL;
    }
    if (fseek(f, 0, SEEK_END) == 0 && (size = ftell(f)) >= 0 &&
        fseek(f, 0, SEEK_SET) == 0) {
        buf = malloc((size_t)size + 1);
        if (buf != NULL && fread(buf, 1, (size_t)size, f) == (size_t)size) {
            *n = (size_t)size;
        } else {
            free(buf);
            buf = NULL;
        }
    }
    fclose(f);
    return buf;
}

typedef struct {
    unsigned char buf[65536];
    size_t len;
    size_t calls;
    size_t stop_after; /* stop at this call; 0 never */
} collect;

static int collect_sink(void *ctx, const unsigned char *buf, size_t n)
{
    collect *c = (collect *)ctx;
    c->calls++;
    if (c->stop_after != 0 && c->calls >= c->stop_after) {
        return 1;
    }
    if (n > sizeof c->buf - c->len) {
        return 1;
    }
    memcpy(c->buf + c->len, buf, n);
    c->len += n;
    return 0;
}

static void test_table(void)
{
    const zuarchive_api_v1 *api = zuarchive_static_api();
    CHECK(api != NULL);
    CHECK(api == zuarchive_static_api());
    CHECK(api->abi_version == ZUARCHIVE_ABI_VERSION);
    CHECK(api->struct_size == sizeof(zuarchive_api_v1));
    CHECK(zuar_archive_abi_version() == ZUARCHIVE_ABI_VERSION);
    /* Each slot is the function of its name: the table adds nothing. */
    CHECK(api->abi == zuar_archive_abi_version);
    CHECK(api->limits_default == zuar_archive_limits_default);
    CHECK(api->open_mem == zuar_archive_open_mem);
    CHECK(api->open_path == zuar_archive_open_path);
    CHECK(api->close == zuar_archive_close);
    CHECK(api->format == zuar_archive_format);
    CHECK(api->count == zuar_archive_count);
    CHECK(api->entry_at == zuar_archive_entry_at);
    CHECK(api->find == zuar_archive_find);
    CHECK(api->read == zuar_archive_read);
    CHECK(api->stream == zuar_archive_stream);
    CHECK(api->cfb_stream == zuar_archive_cfb_stream);
    CHECK(api->free_bytes == zuar_archive_free_bytes);
    CHECK(api->status_string == zuar_status_string);
}

static void test_status_strings(void)
{
    int i, j;
    for (i = 0; i <= ZUAR_E_BUSY; i++) {
        const char *s = zuar_status_string((zuar_status)i);
        CHECK(s != NULL && s[0] != '\0');
        CHECK(strcmp(s, "unknown status") != 0);
        for (j = 0; j < i; j++) {
            CHECK(strcmp(s, zuar_status_string((zuar_status)j)) != 0);
        }
    }
    CHECK(strcmp(zuar_status_string((zuar_status)(ZUAR_E_BUSY + 1)),
                 "unknown status") == 0);
    CHECK(strcmp(zuar_status_string((zuar_status)-1), "unknown status") == 0);
}

static void test_limits(void)
{
    zuar_archive_limits lim;
    zuar_archive *a = NULL;
    size_t n = 0;
    unsigned char *zip = slurp(ZIP_ONE, &n);

    CHECK(zip != NULL);
    CHECK(zuar_archive_limits_default(NULL) == ZUAR_E_ARG);
    memset(&lim, 0, sizeof lim);
    lim.struct_size = (uint32_t)sizeof lim - 1;
    CHECK(zuar_archive_limits_default(&lim) == ZUAR_E_ARG);
    lim.struct_size = (uint32_t)sizeof lim;
    CHECK(zuar_archive_limits_default(&lim) == ZUAR_OK);
    /* archive_limits()'s defaults, R/limits.R. */
    CHECK(lim.max_entries == 1e6);
    CHECK(lim.max_member == 1073741824.0);
    CHECK(lim.max_total == 4294967296.0);
    CHECK(lim.max_ratio == 1000.0);
    CHECK(lim.max_name == 4096.0);

    /* A struct too small for the fields is refused before it is read. */
    lim.struct_size = (uint32_t)sizeof lim - 1;
    a = (zuar_archive *)&lim; /* not NULL: open must reset it */
    CHECK(zuar_archive_open_mem(&a, zip, n, ZUAR_FORMAT_NONE, &lim) ==
          ZUAR_E_ARG);
    CHECK(a == NULL);

    /* The ranges of zuarchive.h, at each end. */
    lim.struct_size = (uint32_t)sizeof lim;
#define OPENS(field, value, want)                                          \
    do {                                                                   \
        zuar_archive_limits l = lim;                                       \
        l.field = (value);                                                 \
        CHECK(zuar_archive_open_mem(&a, zip, n, ZUAR_FORMAT_NONE, &l) ==   \
              (want));                                                     \
        zuar_archive_close(&a);                                            \
    } while (0)
    OPENS(max_entries, 0, ZUAR_E_ARG);
    OPENS(max_entries, 1, ZUAR_OK);
    OPENS(max_entries, 2147483647.0, ZUAR_OK);
    OPENS(max_entries, 2147483648.0, ZUAR_E_ARG);
    OPENS(max_entries, 1.5, ZUAR_E_ARG);
    OPENS(max_member, 9007199254740992.0, ZUAR_OK);
    OPENS(max_member, 9007199254740994.0, ZUAR_E_ARG);
    OPENS(max_total, 0, ZUAR_E_ARG);
    OPENS(max_ratio, 1.5, ZUAR_OK);
    OPENS(max_ratio, 0.5, ZUAR_E_ARG);
    OPENS(max_name, 0, ZUAR_E_ARG);
    /* hello.txt is 9 bytes of name and 18 of data. */
    OPENS(max_name, 8, ZUAR_E_LIMIT_NAME);
    OPENS(max_name, 9, ZUAR_OK);
    OPENS(max_total, 17, ZUAR_E_LIMIT_TOTAL);
    OPENS(max_total, 18, ZUAR_OK);
#undef OPENS
    free(zip);
}

static void test_open_refusals(void)
{
    zuar_archive *a = NULL;
    size_t n = 0;
    unsigned char *zip = slurp(ZIP_ONE, &n);
    unsigned char *cfb;
    size_t cn = 0;
    static const unsigned char junk[600] = {0};

    cfb = slurp(CFB_V3, &cn);
    CHECK(zip != NULL && cfb != NULL);
    CHECK(zuar_archive_open_mem(NULL, zip, n, ZUAR_FORMAT_NONE, NULL) ==
          ZUAR_E_ARG);
    CHECK(zuar_archive_open_mem(&a, NULL, 1, ZUAR_FORMAT_NONE, NULL) ==
          ZUAR_E_ARG);
    CHECK(a == NULL);
    CHECK(zuar_archive_open_mem(&a, zip, n, (zuar_format)4, NULL) ==
          ZUAR_E_ARG);
    CHECK(zuar_archive_open_mem(&a, zip, n, (zuar_format)-1, NULL) ==
          ZUAR_E_ARG);
    /* A format that contradicts the magic number. */
    CHECK(zuar_archive_open_mem(&a, zip, n, ZUAR_FORMAT_CFB, NULL) ==
          ZUAR_E_ARG);
    CHECK(zuar_archive_open_mem(&a, cfb, cn, ZUAR_FORMAT_ZIP, NULL) ==
          ZUAR_E_ARG);
    CHECK(a == NULL);
    /* No magic number and no format; empty input likewise. */
    CHECK(zuar_archive_open_mem(&a, junk, sizeof junk, ZUAR_FORMAT_NONE,
                                NULL) == ZUAR_E_UNSUPPORTED);
    CHECK(zuar_archive_open_mem(&a, NULL, 0, ZUAR_FORMAT_NONE, NULL) ==
          ZUAR_E_UNSUPPORTED);
    /* With a format, bytes with no magic go to that reader, which refuses
     * them as it would in R. */
    CHECK(zuar_archive_open_mem(&a, junk, sizeof junk, ZUAR_FORMAT_ZIP,
                                NULL) == ZUAR_E_MALFORMED);
    CHECK(a == NULL);
    /* The given format, matching the bytes, opens. */
    CHECK(zuar_archive_open_mem(&a, zip, n, ZUAR_FORMAT_ZIP, NULL) ==
          ZUAR_OK);
    CHECK(zuar_archive_format(a) == ZUAR_FORMAT_ZIP);
    zuar_archive_close(&a);

    CHECK(zuar_archive_open_path(NULL, ZIP_ONE, ZUAR_FORMAT_NONE, NULL) ==
          ZUAR_E_ARG);
    CHECK(zuar_archive_open_path(&a, NULL, ZUAR_FORMAT_NONE, NULL) ==
          ZUAR_E_ARG);
    CHECK(zuar_archive_open_path(&a, FIXTURES "no-such-file.zip",
                                 ZUAR_FORMAT_NONE, NULL) == ZUAR_E_OPEN);
    CHECK(a == NULL);
    free(zip);
    free(cfb);
}

/* Every call on a NULL archive, which is what a closed one is. */
static void check_closed(zuar_archive *a)
{
    size_t n = 7, index = 7;
    unsigned char *out = NULL;
    uint64_t delivered = 9;
    zuar_archive_entry e;
    collect c;

    memset(&c, 0, sizeof c);
    e.struct_size = (uint32_t)sizeof e;
    CHECK(zuar_archive_format(a) == ZUAR_FORMAT_NONE);
    CHECK(zuar_archive_count(a, &n) == ZUAR_E_CLOSED);
    CHECK(n == 7);
    CHECK(zuar_archive_entry_at(a, 0, &e) == ZUAR_E_CLOSED);
    CHECK(zuar_archive_find(a, "hello.txt", 9, &index) == ZUAR_E_CLOSED);
    CHECK(zuar_archive_read(a, 0, &out, &n) == ZUAR_E_CLOSED);
    CHECK(out == NULL);
    CHECK(zuar_archive_stream(a, 0, 0, collect_sink, &c, &delivered) ==
          ZUAR_E_CLOSED);
    CHECK(delivered == 0);
    CHECK(c.calls == 0);
    CHECK(zuar_archive_cfb_stream(a, "x", 1, &out, &n) == ZUAR_E_CLOSED);
}

static void test_lifecycle(void)
{
    zuar_archive *a = NULL;
    zuar_archive *alias;
    size_t n = 0, count = 0, index = 99, len = 0;
    unsigned char *zip = slurp(ZIP_ONE, &n);
    unsigned char *out = NULL;
    collect c;
    uint64_t delivered = 0;

    CHECK(zip != NULL);
    check_closed(NULL);
    /* close on NULL and on a pointer to NULL does nothing. */
    zuar_archive_close(NULL);
    zuar_archive_close(&a);
    CHECK(a == NULL);

    CHECK(zuar_archive_open_mem(&a, zip, n, ZUAR_FORMAT_NONE, NULL) ==
          ZUAR_OK);
    CHECK(a != NULL);
    alias = a;
    CHECK(zuar_archive_count(a, &count) == ZUAR_OK && count == 1);
    CHECK(zuar_archive_find(a, "hello.txt", 9, &index) == ZUAR_OK);
    CHECK(index == 0);

    /* A sink that stops: ZUAR_E_SINK, with the bytes it took counted; the
     * archive then reads the member whole, as if nothing had happened. */
    memset(&c, 0, sizeof c);
    c.stop_after = 2;
    CHECK(zuar_archive_stream(a, 0, 5, collect_sink, &c, &delivered) ==
          ZUAR_E_SINK);
    CHECK(delivered == 5);
    CHECK(zuar_archive_read(a, 0, &out, &len) == ZUAR_OK);
    CHECK(len == sizeof HELLO_ZIP - 1 &&
          memcmp(out, HELLO_ZIP, len) == 0);
    zuar_archive_free_bytes(out);
    out = NULL;
    /* And streams it twice the same way. */
    memset(&c, 0, sizeof c);
    CHECK(zuar_archive_stream(a, 0, 5, collect_sink, &c, &delivered) ==
          ZUAR_OK);
    CHECK(delivered == 18 && c.calls == 4 && c.len == 18);
    CHECK(memcmp(c.buf, HELLO_ZIP, 18) == 0);
    memset(&c, 0, sizeof c);
    CHECK(zuar_archive_stream(a, 0, 0, collect_sink, &c, NULL) == ZUAR_OK);
    CHECK(c.len == 18 && memcmp(c.buf, HELLO_ZIP, 18) == 0);

    /* Close sets the caller's pointer to NULL: a second close through it
     * does nothing, and every use after it is ZUAR_E_CLOSED. */
    zuar_archive_close(&a);
    CHECK(a == NULL);
    zuar_archive_close(&a);
    CHECK(a == NULL);
    check_closed(a);
    /* alias still holds the freed address; nothing can detect a use
     * through it (zuarchive.h says so), so none is made. */
    (void)alias;
    zuar_archive_free_bytes(NULL);
    free(zip);
}

/* ---- a sink that calls back into the archive it is fed from (#48) ----
 *
 * Each reader keeps per-reader scratch (ZIP's push member and chunk, tar's
 * chunk, the Compound File reader's sector buffer and chain) that a stream
 * uses across sink calls, so a sink that called back into the same
 * archive freed or overwrote it under the outer call: a use after free
 * under ASan, or a Compound File stream returning ZUAR_OK with the wrong
 * bytes. Every such call is now ZUAR_E_BUSY, and a close from the sink is
 * put off until the outer call returns. The oracle: the documented status
 * for each inner call, and the outer stream's bytes equal to a plain read
 * of the same member; run under ASan (platform.sh) for the rest. */
typedef struct {
    zuar_archive **pa;
    size_t other;  /* a member for the inner call */
    zuar_member *m; /* a member opened before the stream */
    int mode;
    int calls;
    zuar_status inner, inner2;
    unsigned char *buf;
    size_t len, cap;
} reenter;

static int reenter_sink(void *ctx, const unsigned char *buf, size_t n)
{
    reenter *r = (reenter *)ctx;
    zuar_archive *a = *r->pa;

    if (r->calls++ == 0) {
        unsigned char *out = NULL, piece[16];
        size_t len = 0, got = 7;
        zuar_member *m = NULL;
        collect c;
        memset(&c, 0, sizeof c);
        switch (r->mode) {
        case 0:
            r->inner = zuar_archive_read(a, r->other, &out, &len);
            r->inner2 = out == NULL && len == 0 ? ZUAR_OK : ZUAR_E_ARG;
            break;
        case 1:
            r->inner = zuar_archive_stream(a, r->other, 0, collect_sink, &c,
                                           NULL);
            r->inner2 = c.calls == 0 ? ZUAR_OK : ZUAR_E_ARG;
            break;
        case 2:
            r->inner = zuar_archive_member_open(a, r->other, &m);
            r->inner2 = m == NULL ? ZUAR_OK : ZUAR_E_ARG;
            zuar_member_close(&m);
            break;
        case 3:
            r->inner = zuar_member_read(r->m, piece, sizeof piece, &got);
            r->inner2 = got == 0 ? ZUAR_OK : ZUAR_E_ARG;
            break;
        case 4:
            r->inner = zuar_archive_cfb_stream(a, "x", 1, &out, &len);
            r->inner2 = out == NULL ? ZUAR_OK : ZUAR_E_ARG;
            break;
        default:
            /* Close: the caller's pointer is NULL at once, the archive
             * freed once the outer call returns. */
            zuar_archive_close(r->pa);
            r->inner = *r->pa == NULL ? ZUAR_E_BUSY : ZUAR_E_ARG;
            r->inner2 = ZUAR_OK;
            break;
        }
        zuar_archive_free_bytes(out);
    }
    if (n > r->cap - r->len) {
        size_t cap = r->cap ? r->cap * 2 : 4096;
        unsigned char *p;
        while (n > cap - r->len) {
            cap *= 2;
        }
        p = realloc(r->buf, cap);
        if (p == NULL) {
            return 1;
        }
        r->buf = p;
        r->cap = cap;
    }
    memcpy(r->buf + r->len, buf, n);
    r->len += n;
    return 0;
}

static void reenter_one(const char *path, int from_mem, const char *name,
                        const char *other)
{
    size_t fn = 0, index = 0, other_index = 0, want_len = 0;
    unsigned char *file = from_mem ? slurp(path, &fn) : NULL;
    unsigned char *want = NULL;
    zuar_archive *a = NULL;

    for (int mode = 0; mode <= 5; mode++) {
        reenter r;
        zuar_status st;
        memset(&r, 0, sizeof r);
        a = NULL;
        st = from_mem ? zuar_archive_open_mem(&a, file, fn, ZUAR_FORMAT_NONE,
                                              NULL)
                      : zuar_archive_open_path(&a, path, ZUAR_FORMAT_NONE,
                                               NULL);
        CHECK(st == ZUAR_OK);
        if (st != ZUAR_OK) {
            break;
        }
        CHECK(zuar_archive_find(a, name, strlen(name), &index) == ZUAR_OK);
        CHECK(zuar_archive_find(a, other, strlen(other), &other_index) ==
              ZUAR_OK);
        if (want == NULL) {
            CHECK(zuar_archive_read(a, index, &want, &want_len) == ZUAR_OK);
            CHECK(want_len > 1000);
        }
        r.pa = &a;
        r.other = other_index;
        r.mode = mode;
        if (mode == 3) {
            CHECK(zuar_archive_member_open(a, other_index, &r.m) == ZUAR_OK);
        }
        st = zuar_archive_stream(a, index, 1000, reenter_sink, &r, NULL);
        CHECK(st == ZUAR_OK);
        CHECK(r.inner == ZUAR_E_BUSY);
        CHECK(r.inner2 == ZUAR_OK);
        CHECK(r.len == want_len && memcmp(r.buf, want, want_len) == 0);
        if (mode == 3) {
            /* Once the stream has returned, the member reads again. */
            unsigned char piece[16];
            size_t got = 0;
            CHECK(zuar_member_read(r.m, piece, sizeof piece, &got) ==
                  ZUAR_OK);
            CHECK(got > 0);
            zuar_member_close(&r.m);
        }
        if (mode == 5) {
            CHECK(a == NULL);
            check_closed(a);
        } else {
            /* Not busy once the outer call has returned. */
            unsigned char *out = NULL;
            size_t len = 0;
            CHECK(zuar_archive_read(a, other_index, &out, &len) == ZUAR_OK);
            zuar_archive_free_bytes(out);
        }
        zuar_archive_close(&a);
        free(r.buf);
    }
    zuar_archive_free_bytes(want);
    free(file);
}

static void test_reentry(void)
{
    for (int mem = 0; mem <= 1; mem++) {
        reenter_one(ZIP_WINDOW, mem, "window.txt", "window.txt");
        reenter_one(ZIP_ZSTD, mem, "text.txt", "random.bin");
        reenter_one(TAR_GZ, mem, "tree/data.bin", "tree/hard.txt");
        reenter_one(CFB_V3, mem, CFB_BIG, CFB_OTHER);
    }
    CHECK(strcmp(zuar_status_string(ZUAR_E_BUSY), "unknown status") != 0);
}

/* ---- a path archive across fork() (#56) ----------------------------------
 *
 * Opened, then forked: parent and child share the descriptor and, with
 * seek-then-read, its file offset, so a seek in one and a read in the
 * other interleaved (wrong bytes with ZUAR_OK from tar, ZUAR_E_CRC or
 * _MALFORMED from ZIP). Reads are positioned now. The oracle: every
 * member's bytes, read by four children and the parent at once, many
 * times, equal to what the parent read before the fork. */
#if !defined(_WIN32)
static int fork_reads(zuar_archive *a, size_t n, unsigned char **want,
                      const size_t *want_len)
{
    int bad = 0;
    for (int rep = 0; rep < 40; rep++) {
        for (size_t i = 0; i < n; i++) {
            unsigned char *out = NULL;
            size_t len = 0;
            if (zuar_archive_read(a, i, &out, &len) != ZUAR_OK ||
                len != want_len[i] ||
                (len > 0 && memcmp(out, want[i], len) != 0)) {
                bad++;
            }
            zuar_archive_free_bytes(out);
        }
    }
    return bad;
}

static void fork_one(const char *path)
{
    enum { KIDS = 4 };
    zuar_archive *a = NULL;
    size_t n = 0;
    unsigned char **want;
    size_t *want_len;
    pid_t kids[KIDS];
    int bad_kids = 0, bad_parent;

    CHECK(zuar_archive_open_path(&a, path, ZUAR_FORMAT_NONE, NULL) ==
          ZUAR_OK);
    if (a == NULL) {
        return;
    }
    CHECK(zuar_archive_count(a, &n) == ZUAR_OK);
    want = calloc(n + 1, sizeof *want);
    want_len = calloc(n + 1, sizeof *want_len);
    for (size_t i = 0; i < n; i++) {
        zuar_archive_entry e;
        e.struct_size = (uint32_t)sizeof e;
        CHECK(zuar_archive_entry_at(a, i, &e) == ZUAR_OK);
        CHECK(zuar_archive_read(a, i, &want[i], &want_len[i]) == ZUAR_OK);
    }
    fflush(stdout);
    fflush(stderr);
    for (int k = 0; k < KIDS; k++) {
        kids[k] = fork();
        if (kids[k] == 0) {
            _exit(fork_reads(a, n, want, want_len) == 0 ? 0 : 1);
        }
        CHECK(kids[k] > 0);
    }
    bad_parent = fork_reads(a, n, want, want_len);
    for (int k = 0; k < KIDS; k++) {
        int ws = 0;
        if (kids[k] > 0 && (waitpid(kids[k], &ws, 0) != kids[k] ||
                            !WIFEXITED(ws) || WEXITSTATUS(ws) != 0)) {
            bad_kids++;
        }
    }
    CHECK(bad_parent == 0);
    CHECK(bad_kids == 0);
    if (bad_parent != 0 || bad_kids != 0) {
        fprintf(stderr, "  fork: %s: parent %d bad reads, %d children\n",
                path, bad_parent, bad_kids);
    }
    for (size_t i = 0; i < n; i++) {
        zuar_archive_free_bytes(want[i]);
    }
    free(want);
    free(want_len);
    zuar_archive_close(&a);
}
#endif

static void test_fork(void)
{
#if !defined(_WIN32)
    fork_one(ZIP_WINDOW);
    fork_one(ZIP_ZSTD);
    fork_one(TAR_USTAR);
    fork_one(TAR_GZ);
    fork_one(CFB_V3);
#endif
}

static void test_argument_refusals(void)
{
    zuar_archive *a = NULL;
    size_t n = 0, index = 0, len = 0, count = 0;
    unsigned char *zip = slurp(ZIP_ONE, &n);
    unsigned char *out = NULL;
    zuar_archive_entry e;
    collect c;
    uint64_t delivered = 1;

    CHECK(zuar_archive_open_mem(&a, zip, n, ZUAR_FORMAT_NONE, NULL) ==
          ZUAR_OK);
    CHECK(zuar_archive_count(a, NULL) == ZUAR_E_ARG);
    CHECK(zuar_archive_count(a, &count) == ZUAR_OK && count == 1);

    memset(&e, 0, sizeof e);
    CHECK(zuar_archive_entry_at(a, 0, NULL) == ZUAR_E_ARG);
    e.struct_size = (uint32_t)sizeof e - 1;
    CHECK(zuar_archive_entry_at(a, 0, &e) == ZUAR_E_ARG);
    CHECK(e.name == NULL);
    e.struct_size = (uint32_t)sizeof e;
    CHECK(zuar_archive_entry_at(a, count, &e) == ZUAR_E_ARG);
    CHECK(zuar_archive_entry_at(a, (size_t)-1, &e) == ZUAR_E_ARG);
    CHECK(zuar_archive_entry_at(a, count - 1, &e) == ZUAR_OK);
    CHECK(e.name_len == 9 && strcmp(e.name, "hello.txt") == 0);
    CHECK(e.size == 18 && e.type == ZUAR_TYPE_FILE && e.encrypted == 0);

    CHECK(zuar_archive_find(a, NULL, 9, &index) == ZUAR_E_ARG);
    CHECK(zuar_archive_find(a, "hello.txt", 0, &index) == ZUAR_E_ARG);
    CHECK(zuar_archive_find(a, "hello.txt", 9, NULL) == ZUAR_E_ARG);
    CHECK(zuar_archive_find(a, "hello.tx", 8, &index) == ZUAR_E_NO_MEMBER);
    /* len counts the bytes: the NUL is not part of the name. */
    CHECK(zuar_archive_find(a, "hello.txt", 10, &index) == ZUAR_E_NO_MEMBER);

    CHECK(zuar_archive_read(a, 0, NULL, &len) == ZUAR_E_ARG);
    CHECK(zuar_archive_read(a, 0, &out, NULL) == ZUAR_E_ARG);
    CHECK(zuar_archive_read(a, count, &out, &len) == ZUAR_E_ARG);
    CHECK(out == NULL);

    memset(&c, 0, sizeof c);
    CHECK(zuar_archive_stream(a, 0, 0, NULL, &c, &delivered) == ZUAR_E_ARG);
    CHECK(delivered == 0);
    CHECK(zuar_archive_stream(a, count, 0, collect_sink, &c, NULL) ==
          ZUAR_E_ARG);
    /* A chunk of any size: SIZE_MAX hands the member over in one piece. */
    CHECK(zuar_archive_stream(a, 0, (size_t)-1, collect_sink, &c, &delivered)
          == ZUAR_OK);
    CHECK(c.calls == 1 && delivered == 18);
    memset(&c, 0, sizeof c);
    CHECK(zuar_archive_stream(a, 0, 1, collect_sink, &c, &delivered) ==
          ZUAR_OK);
    CHECK(c.calls == 18 && delivered == 18);

    /* cfb_stream on a ZIP. */
    CHECK(zuar_archive_cfb_stream(a, "hello.txt", 9, &out, &len) ==
          ZUAR_E_ARG);
    zuar_archive_close(&a);
    free(zip);
}

static void test_formats(void)
{
    zuar_archive *a = NULL;
    unsigned char *out = NULL;
    size_t len = 0, index = 0, count = 0;
    size_t n = 0;
    unsigned char *tar = slurp(TAR_USTAR, &n);

    /* tar from bytes; Compound File from a path. */
    CHECK(zuar_archive_open_mem(&a, tar, n, ZUAR_FORMAT_NONE, NULL) ==
          ZUAR_OK);
    CHECK(zuar_archive_format(a) == ZUAR_FORMAT_TAR);
    CHECK(zuar_archive_find(a, "hello.txt", 9, &index) == ZUAR_OK);
    CHECK(zuar_archive_read(a, index, &out, &len) == ZUAR_OK);
    CHECK(len == 18 && memcmp(out, HELLO_ZIP, 18) == 0);
    zuar_archive_free_bytes(out);
    CHECK(zuar_archive_cfb_stream(a, "hello.txt", 9, &out, &len) ==
          ZUAR_E_ARG);
    zuar_archive_close(&a);
    free(tar);

    CHECK(zuar_archive_open_path(&a, CFB_V3, ZUAR_FORMAT_NONE, NULL) ==
          ZUAR_OK);
    CHECK(zuar_archive_format(a) == ZUAR_FORMAT_CFB);
    CHECK(zuar_archive_count(a, &count) == ZUAR_OK && count == 25);
    /* "Root Entry/one" is one byte; a storage reads as none. */
    CHECK(zuar_archive_cfb_stream(a, "one", 3, &out, &len) == ZUAR_OK);
    CHECK(len == 1);
    zuar_archive_free_bytes(out);
    CHECK(zuar_archive_find(a, "Root Entry/one", 14, &index) == ZUAR_OK);
    CHECK(zuar_archive_read(a, index, &out, &len) == ZUAR_OK && len == 1);
    zuar_archive_free_bytes(out);
    CHECK(zuar_archive_cfb_stream(a, "d1", 2, &out, &len) == ZUAR_OK);
    CHECK(len == 0 && out != NULL);
    zuar_archive_free_bytes(out);
    CHECK(zuar_archive_cfb_stream(a, "empty", 5, &out, &len) == ZUAR_OK);
    CHECK(len == 0 && out != NULL);
    zuar_archive_free_bytes(out);
    CHECK(zuar_archive_cfb_stream(a, "nope", 4, &out, &len) ==
          ZUAR_E_NO_MEMBER);
    CHECK(zuar_archive_cfb_stream(a, NULL, 1, &out, &len) == ZUAR_E_ARG);
    CHECK(zuar_archive_cfb_stream(a, "one", 0, &out, &len) == ZUAR_E_ARG);
    CHECK(zuar_archive_cfb_stream(a, "one", 3, NULL, &len) == ZUAR_E_ARG);
    CHECK(zuar_archive_cfb_stream(a, "one", 3, &out, NULL) == ZUAR_E_ARG);
    zuar_archive_close(&a);
}

/* ---- the pull reader (roadmap Stage 8) --------------------------------- */

/* Pulls member index of a whole in pieces of cap, into out (out_cap
 * bytes): the status that ended it, the bytes in *len, and the reads that
 * returned fewer than cap bytes but more than 0 before the last one in
 * *ragged. */
static zuar_status pull_all(zuar_archive *a, size_t index, size_t cap,
                            unsigned char *out, size_t out_cap, size_t *len,
                            int *ragged)
{
    zuar_member *m = NULL;
    unsigned char *piece;
    zuar_status st;
    int short_seen = 0;

    *len = 0;
    *ragged = 0;
    st = zuar_archive_member_open(a, index, &m);
    if (st != ZUAR_OK) {
        CHECK(m == NULL);
        return st;
    }
    piece = malloc(cap);
    CHECK(piece != NULL);
    if (piece == NULL) {
        zuar_member_close(&m);
        return ZUAR_E_NOMEM;
    }
    for (;;) {
        size_t got = 99;
        st = zuar_member_read(m, piece, cap, &got);
        if (st != ZUAR_OK) {
            CHECK(got == 0);
            break;
        }
        CHECK(got <= cap);
        if (got == 0) {
            break;
        }
        if (short_seen) {
            *ragged = 1;
        }
        if (got < cap) {
            short_seen = 1;
        }
        if (got > out_cap - *len) {
            st = ZUAR_E_ARG;
            break;
        }
        memcpy(out + *len, piece, got);
        *len += got;
    }
    free(piece);
    zuar_member_close(&m);
    CHECK(m == NULL);
    return st;
}

static zuar_status open_file(zuar_archive **a, const char *path,
                             unsigned char **bytes)
{
    size_t n = 0;
    *bytes = slurp(path, &n);
    CHECK(*bytes != NULL);
    return zuar_archive_open_mem(a, *bytes, n, ZUAR_FORMAT_NONE, NULL);
}

/* Every member of a, pulled in each cap, gives zuar_archive_read()'s bytes
 * and status. */
static void check_pull_equals_read(const char *path)
{
    static const size_t caps[] = {1, 7, 4096, 65536};
    static unsigned char got[1 << 20];
    zuar_archive *a = NULL;
    unsigned char *bytes = NULL;
    size_t count = 0, i, k;

    CHECK(open_file(&a, path, &bytes) == ZUAR_OK);
    CHECK(zuar_archive_count(a, &count) == ZUAR_OK && count > 0);
    for (i = 0; i < count; i++) {
        unsigned char *want = NULL;
        size_t want_len = 0;
        zuar_status w = zuar_archive_read(a, i, &want, &want_len);
        for (k = 0; k < sizeof caps / sizeof caps[0] + 1; k++) {
            size_t cap = k < sizeof caps / sizeof caps[0]
                             ? caps[k]
                             : (want_len > 0 ? want_len : 1);
            size_t len = 0;
            int ragged = 0;
            zuar_status p = pull_all(a, i, cap, got, sizeof got, &len,
                                     &ragged);
            CHECK(p == w);
            CHECK(!ragged);
            if (w == ZUAR_OK) {
                CHECK(len == want_len);
                CHECK(len == 0 || memcmp(got, want, len) == 0);
            }
        }
        zuar_archive_free_bytes(want);
    }
    zuar_archive_close(&a);
    free(bytes);
}

static void test_pull(void)
{
    zuar_archive *a = NULL, *b = NULL;
    zuar_member *m = NULL, *m2 = NULL, *alias;
    unsigned char *bytes = NULL, *bytes2 = NULL, *want = NULL;
    unsigned char buf[8192], one[1];
    size_t got = 0, len = 0, index = 0, i;
    int ragged = 0;
    unsigned char all[16384];

    check_pull_equals_read(ZIP_ONE);
    check_pull_equals_read(ZIP_WINDOW);
    check_pull_equals_read(ZIP_ZSTD);
    check_pull_equals_read(ZIP_ZSTD_STORED);
    check_pull_equals_read(TAR_USTAR);
    check_pull_equals_read(TAR_GZ);
    check_pull_equals_read(CFB_V3);

    /* Refusals before a member exists. */
    CHECK(zuar_archive_member_open(NULL, 0, &m) == ZUAR_E_CLOSED);
    CHECK(m == NULL);
    CHECK(open_file(&a, ZIP_ONE, &bytes) == ZUAR_OK);
    CHECK(zuar_archive_member_open(a, 0, NULL) == ZUAR_E_ARG);
    CHECK(zuar_archive_member_open(a, 1, &m) == ZUAR_E_ARG);
    CHECK(m == NULL);
    CHECK(zuar_member_read(NULL, buf, 1, &got) == ZUAR_E_CLOSED);

    /* A member read to its end, then past it: ZUAR_OK with 0, again. */
    CHECK(zuar_archive_member_open(a, 0, &m) == ZUAR_OK && m != NULL);
    CHECK(zuar_member_read(m, NULL, 1, &got) == ZUAR_E_ARG);
    CHECK(zuar_member_read(m, buf, 0, &got) == ZUAR_E_ARG && got == 0);
    CHECK(zuar_member_read(m, buf, 1, NULL) == ZUAR_E_ARG);
    CHECK(zuar_member_read(m, buf, 10, &got) == ZUAR_OK && got == 10);
    CHECK(memcmp(buf, HELLO_ZIP, 10) == 0);
    CHECK(zuar_member_read(m, buf, 10, &got) == ZUAR_OK && got == 8);
    CHECK(memcmp(buf, HELLO_ZIP + 10, 8) == 0);
    for (i = 0; i < 3; i++) {
        got = 99;
        CHECK(zuar_member_read(m, buf, 10, &got) == ZUAR_OK && got == 0);
    }
    /* Close sets it NULL; twice is a no-op; a read through it is
     * ZUAR_E_CLOSED. */
    zuar_member_close(&m);
    CHECK(m == NULL);
    zuar_member_close(&m);
    zuar_member_close(NULL);
    CHECK(zuar_member_read(m, buf, 1, &got) == ZUAR_E_CLOSED);

    /* Two members of one archive at once, read in turn, and the archive's
     * own readers between them. */
    CHECK(zuar_archive_member_open(a, 0, &m) == ZUAR_OK);
    CHECK(zuar_archive_member_open(a, 0, &m2) == ZUAR_OK);
    CHECK(zuar_member_read(m, buf, 3, &got) == ZUAR_OK && got == 3);
    CHECK(zuar_archive_read(a, 0, &want, &len) == ZUAR_OK && len == 18);
    zuar_archive_free_bytes(want);
    CHECK(zuar_member_read(m2, buf + 3, 18, &got) == ZUAR_OK && got == 18);
    CHECK(memcmp(buf + 3, HELLO_ZIP, 18) == 0);
    CHECK(zuar_member_read(m, buf, 18, &got) == ZUAR_OK && got == 15);
    CHECK(memcmp(buf, HELLO_ZIP + 3, 15) == 0);
    zuar_member_close(&m2);

    /* Members closed in another order than they were opened (#38):
     * the middle one of three, then the oldest, each unlinked from the
     * archive's list, so the newest still reads and the archive's close
     * below detaches it alone. Under ASan, a member left linked after its
     * close is a use after free there. */
    {
        zuar_member *m3 = NULL, *m4 = NULL;
        CHECK(zuar_archive_member_open(a, 0, &m2) == ZUAR_OK);
        CHECK(zuar_archive_member_open(a, 0, &m3) == ZUAR_OK);
        CHECK(zuar_archive_member_open(a, 0, &m4) == ZUAR_OK);
        zuar_member_close(&m3);
        CHECK(m3 == NULL);
        zuar_member_close(&m2);
        CHECK(zuar_member_read(m4, buf, 18, &got) == ZUAR_OK && got == 18);
        CHECK(memcmp(buf, HELLO_ZIP, 18) == 0);
        zuar_member_close(&m4);
    }

    /* The archive closed under an open member: the member's reads are
     * ZUAR_E_CLOSED, and it is still closed (and freed) by its own close. */
    alias = m;
    zuar_archive_close(&a);
    CHECK(zuar_member_read(m, buf, 1, &got) == ZUAR_E_CLOSED && got == 0);
    CHECK(m == alias);
    zuar_member_close(&m);
    CHECK(m == NULL);
    free(bytes);

    /* Members of two archives, and one of them closed first. */
    CHECK(open_file(&a, ZIP_ZSTD, &bytes) == ZUAR_OK);
    CHECK(open_file(&b, ZIP_ZSTD_STORED, &bytes2) == ZUAR_OK);
    CHECK(zuar_archive_member_open(a, 0, &m) == ZUAR_OK);
    CHECK(zuar_archive_member_open(b, 0, &m2) == ZUAR_OK);
    CHECK(zuar_member_read(m, buf, 100, &got) == ZUAR_OK && got == 100);
    CHECK(zuar_member_read(m2, all, 100, &got) == ZUAR_OK && got == 100);
    CHECK(memcmp(buf, all, 100) == 0);
    zuar_archive_close(&b);
    CHECK(zuar_member_read(m2, all, 100, &got) == ZUAR_E_CLOSED);
    CHECK(zuar_member_read(m, buf, 8000, &got) == ZUAR_OK && got == 8000);
    CHECK(zuar_member_read(m, buf, 8000, &got) == ZUAR_OK && got == 0);
    zuar_member_close(&m2);
    zuar_member_close(&m);
    zuar_archive_close(&a);
    free(bytes);
    free(bytes2);

    /* A CRC-32 that fails: every byte is handed over first, by reads that
     * return ZUAR_OK, then the call that finds no more is ZUAR_E_CRC, as
     * is every call after it. */
    CHECK(open_file(&a, ZIP_BAD_CRC, &bytes) == ZUAR_OK);
    CHECK(zuar_archive_member_open(a, 0, &m) == ZUAR_OK);
    CHECK(zuar_member_read(m, buf, 20, &got) == ZUAR_OK && got == 20);
    CHECK(zuar_member_read(m, buf, 20, &got) == ZUAR_OK && got == 6);
    CHECK(zuar_member_read(m, buf, 20, &got) == ZUAR_E_CRC && got == 0);
    CHECK(zuar_member_read(m, buf, 20, &got) == ZUAR_E_CRC && got == 0);
    zuar_member_close(&m);
    /* One read of exactly the member: its bytes, then ZUAR_E_CRC. */
    CHECK(zuar_archive_member_open(a, 0, &m) == ZUAR_OK);
    CHECK(zuar_member_read(m, buf, 26, &got) == ZUAR_OK && got == 26);
    CHECK(zuar_member_read(m, one, 1, &got) == ZUAR_E_CRC);
    zuar_member_close(&m);
    CHECK(pull_all(a, 0, 7, all, sizeof all, &len, &ragged) == ZUAR_E_CRC);
    CHECK(len == 26);
    zuar_archive_close(&a);
    free(bytes);

    /* A DEFLATE stream cut short: the whole pieces before the damage, then
     * ZUAR_E_MALFORMED with nothing from the failing call, every time. */
    CHECK(open_file(&a, ZIP_CUT, &bytes) == ZUAR_OK);
    CHECK(zuar_archive_find(a, "cut.txt", 7, &index) == ZUAR_OK);
    CHECK(pull_all(a, index, 7, all, sizeof all, &len, &ragged) ==
          ZUAR_E_MALFORMED);
    CHECK(len % 7 == 0 && len < 1120);
    /* Its good bytes come first: byte by byte, some (the push stream's
     * chunk 1 hands them over too). */
    CHECK(pull_all(a, index, 1, all, sizeof all, &len, &ragged) ==
          ZUAR_E_MALFORMED);
    CHECK(len > 0);
    CHECK(zuar_archive_member_open(a, index, &m) == ZUAR_OK);
    CHECK(zuar_member_read(m, buf, sizeof buf, &got) == ZUAR_E_MALFORMED);
    CHECK(got == 0);
    CHECK(zuar_member_read(m, buf, 1, &got) == ZUAR_E_MALFORMED);
    zuar_member_close(&m);
    zuar_archive_close(&a);
    free(bytes);

    /* A limit refuses at open, with the status zuar_archive_read() has. */
    {
        zuar_archive_limits lim;
        lim.struct_size = (uint32_t)sizeof lim;
        CHECK(zuar_archive_limits_default(&lim) == ZUAR_OK);
        bytes = slurp(ZIP_ONE, &len);
        lim.max_member = 17;
        CHECK(zuar_archive_open_mem(&a, bytes, len, ZUAR_FORMAT_NONE,
                                    &lim) == ZUAR_OK);
        CHECK(zuar_archive_member_open(a, 0, &m) == ZUAR_E_LIMIT_MEMBER);
        CHECK(m == NULL);
        zuar_archive_close(&a);
        lim.max_member = 18;
        CHECK(zuar_archive_open_mem(&a, bytes, len, ZUAR_FORMAT_NONE,
                                    &lim) == ZUAR_OK);
        CHECK(zuar_archive_member_open(a, 0, &m) == ZUAR_OK);
        zuar_member_close(&m);
        zuar_archive_close(&a);
        free(bytes);
    }

    /* A Compound File storage and a tar directory are members of none. */
    CHECK(zuar_archive_open_path(&a, CFB_V3, ZUAR_FORMAT_NONE, NULL) ==
          ZUAR_OK);
    CHECK(zuar_archive_find(a, "Root Entry/d1", 13, &index) == ZUAR_OK);
    CHECK(zuar_archive_member_open(a, index, &m) == ZUAR_OK);
    CHECK(zuar_member_read(m, buf, 1, &got) == ZUAR_OK && got == 0);
    zuar_member_close(&m);
    zuar_archive_close(&a);

    /* The table carries the three. */
    {
        const zuarchive_api_v1 *t = zuarchive_static_api();
        CHECK(t->member_open == zuar_archive_member_open);
        CHECK(t->member_read == zuar_member_read);
        CHECK(t->member_close == zuar_member_close);
        CHECK(t->struct_size >=
              offsetof(zuarchive_api_v1, member_close) +
                  sizeof t->member_close);
    }
}

/* zuar_archive_open_path() takes UTF-8 on every system (zuarchive.h,
 * design section 5, 2026-12-03). A name outside any one code page opens,
 * and reads the fixture's bytes; a path that is not well-formed UTF-8 is
 * ZUAR_E_ARG, refused before anything is opened, so the answer is the same
 * whether or not such a file could exist. */
static void test_utf8_paths(void)
{
    /* "ctest-Ωmega-日本.zip", spelled in UTF-8 bytes. */
    static const char name[] =
        "ctest-\xce\xa9mega-\xe6\x97\xa5\xe6\x9c\xac.zip";
    static const char *const bad[] = {
        "ctest-\xff.zip",          /* a byte UTF-8 never uses */
        "ctest-\xc0\xaf.zip",      /* an overlong "/" */
        "ctest-\xed\xa0\x80.zip",  /* a surrogate, U+D800 */
        "ctest-\xe6\x97.zip",      /* a sequence cut short */
        "ctest-\xf4\x90\x80\x80.zip" /* past U+10FFFF */
    };
    zuar_archive *a;
    unsigned char *zip, *bytes = NULL;
    size_t n, len = 0, i;
    FILE *f;

    zip = slurp(ZIP_ONE, &n);
    CHECK(zip != NULL);
#if defined(_WIN32)
    f = _wfopen(L"ctest-\x03a9mega-\x65e5\x672c.zip", L"wb");
#else
    f = fopen(name, "wb");
#endif
    CHECK(f != NULL);
    if (f != NULL && zip != NULL) {
        CHECK(fwrite(zip, 1, n, f) == n);
        fclose(f);
        a = NULL;
        CHECK(zuar_archive_open_path(&a, name, ZUAR_FORMAT_NONE, NULL) ==
              ZUAR_OK);
        CHECK(a != NULL && zuar_archive_read(a, 0, &bytes, &len) == ZUAR_OK);
        CHECK(len == sizeof HELLO_ZIP - 1 &&
              memcmp(bytes, HELLO_ZIP, len) == 0);
        zuar_archive_free_bytes(bytes);
        zuar_archive_close(&a);
    }
#if defined(_WIN32)
    _wremove(L"ctest-\x03a9mega-\x65e5\x672c.zip");
#else
    remove(name);
#endif
    free(zip);

    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        a = (zuar_archive *)&a; /* not NULL: open must clear it */
        CHECK(zuar_archive_open_path(&a, bad[i], ZUAR_FORMAT_NONE, NULL) ==
              ZUAR_E_ARG);
        CHECK(a == NULL);
    }
    /* Well-formed but absent: the path was accepted, the file is not
     * there. */
    a = NULL;
    CHECK(zuar_archive_open_path(&a, "ctest-\xce\xa9-absent.zip",
                                 ZUAR_FORMAT_NONE, NULL) == ZUAR_E_OPEN);
    CHECK(a == NULL);
}

int main(void)
{
    test_table();
    test_status_strings();
    test_limits();
    test_open_refusals();
    test_lifecycle();
    test_argument_refusals();
    test_formats();
    test_pull();
    test_utf8_paths();
    test_reentry();
    test_fork();
    printf("zuar_capi_test: %d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
