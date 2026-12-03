/* C tests of the C interface (inst/include/zuarchive.h, roadmap Stage 7):
 * its refusals and the lifecycle of an archive, with no R. It includes
 * zuarchive.h alone, as a consumer does. The oracles are the header's own
 * statements: each refusal's documented status, close's documented
 * effect, and the bytes of fixtures whose members are known (written out
 * here, from tests/testthat/fixtures/PROVENANCE). Exit status 0 when every
 * check passes. Run from ctest/ (make -C ctest), so the fixtures are at
 * ../tests/testthat/fixtures. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

#define FIXTURES "../tests/testthat/fixtures/"
#define ZIP_ONE FIXTURES "zip-one.zip" /* hello.txt, HELLO_ZIP */
#define CFB_V3 FIXTURES "cfb/v3-tree.cfb"
#define TAR_USTAR FIXTURES "tar-ustar.tar" /* hello.txt, as ZIP_ONE */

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
    for (i = 0; i <= ZUAR_E_PRIVILEGE; i++) {
        const char *s = zuar_status_string((zuar_status)i);
        CHECK(s != NULL && s[0] != '\0');
        CHECK(strcmp(s, "unknown status") != 0);
        for (j = 0; j < i; j++) {
            CHECK(strcmp(s, zuar_status_string((zuar_status)j)) != 0);
        }
    }
    CHECK(strcmp(zuar_status_string((zuar_status)(ZUAR_E_PRIVILEGE + 1)),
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

int main(void)
{
    test_table();
    test_status_strings();
    test_limits();
    test_open_refusals();
    test_lifecycle();
    test_argument_refusals();
    test_formats();
    printf("zuar_capi_test: %d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
