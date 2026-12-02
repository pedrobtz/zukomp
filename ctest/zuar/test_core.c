/* C tests of the R-free core. Oracles: the magic numbers as the
 * specifications state them (written out here, not taken from the core),
 * and the documented ranges of the limits. Exit status 0 when every check
 * passes; each failure prints its line. */
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "zuar_core.h"
#include "zuar_zip.h"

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

/* APPNOTE.TXT 4.3.7 and 4.3.16; [MS-CFB] 2.2; POSIX ustar; GNU tar. */
static const unsigned char ZIP_LOCAL[] = {0x50, 0x4b, 0x03, 0x04};
static const unsigned char ZIP_EOCD[] = {0x50, 0x4b, 0x05, 0x06};
static const unsigned char CFB[] = {0xd0, 0xcf, 0x11, 0xe0,
                                    0xa1, 0xb1, 0x1a, 0xe1};
static const unsigned char USTAR[] = {'u', 's', 't', 'a', 'r', 0};
static const unsigned char GNU[] = {'u', 's', 't', 'a', 'r', ' ', ' ', 0};

static void place(unsigned char *buf, size_t n, size_t at,
                  const unsigned char *m, size_t mlen)
{
    memset(buf, '.', n);
    memcpy(buf + at, m, mlen);
}

static void test_detect(void)
{
    unsigned char buf[600];

    CHECK(zuar_detect(NULL, 0) == ZUAR_FORMAT_NONE);
    CHECK(zuar_detect(NULL, 10) == ZUAR_FORMAT_NONE);
    CHECK(zuar_detect(ZIP_LOCAL, 4) == ZUAR_FORMAT_ZIP);
    CHECK(zuar_detect(ZIP_LOCAL, 3) == ZUAR_FORMAT_NONE);
    CHECK(zuar_detect(ZIP_EOCD, 4) == ZUAR_FORMAT_ZIP);
    CHECK(zuar_detect(CFB, 8) == ZUAR_FORMAT_CFB);
    CHECK(zuar_detect(CFB, 7) == ZUAR_FORMAT_NONE);

    place(buf, sizeof buf, 257, USTAR, sizeof USTAR);
    CHECK(zuar_detect(buf, 262) == ZUAR_FORMAT_NONE);
    CHECK(zuar_detect(buf, 263) == ZUAR_FORMAT_TAR);
    CHECK(zuar_detect(buf, 264) == ZUAR_FORMAT_TAR);

    place(buf, sizeof buf, 257, GNU, sizeof GNU);
    CHECK(zuar_detect(buf, 264) == ZUAR_FORMAT_NONE);
    CHECK(zuar_detect(buf, 265) == ZUAR_FORMAT_TAR);
    CHECK(zuar_detect(buf, 266) == ZUAR_FORMAT_TAR);

    place(buf, sizeof buf, 256, USTAR, sizeof USTAR);
    CHECK(zuar_detect(buf, sizeof buf) == ZUAR_FORMAT_NONE);
    place(buf, sizeof buf, 258, USTAR, sizeof USTAR);
    CHECK(zuar_detect(buf, sizeof buf) == ZUAR_FORMAT_NONE);
    place(buf, sizeof buf, 1, ZIP_LOCAL, sizeof ZIP_LOCAL);
    CHECK(zuar_detect(buf, sizeof buf) == ZUAR_FORMAT_NONE);

    /* ZIP and CFB win over tar in the same bytes. */
    place(buf, sizeof buf, 257, USTAR, sizeof USTAR);
    memcpy(buf, ZIP_LOCAL, sizeof ZIP_LOCAL);
    CHECK(zuar_detect(buf, sizeof buf) == ZUAR_FORMAT_ZIP);
    memcpy(buf, CFB, sizeof CFB);
    CHECK(zuar_detect(buf, sizeof buf) == ZUAR_FORMAT_CFB);

    CHECK(strcmp(zuar_format_name(ZUAR_FORMAT_ZIP), "zip") == 0);
    CHECK(strcmp(zuar_format_name(ZUAR_FORMAT_TAR), "tar") == 0);
    CHECK(strcmp(zuar_format_name(ZUAR_FORMAT_CFB), "cfb") == 0);
    CHECK(zuar_format_name(ZUAR_FORMAT_NONE) == NULL);
    CHECK(zuar_format_name((zuar_format)42) == NULL);
}

static void defaults(double *v)
{
    v[0] = 1e6;
    v[1] = 1073741824.0;
    v[2] = 4294967296.0;
    v[3] = 1000;
    v[4] = 4096;
}

static void test_limits(void)
{
    double v[ZUAR_N_LIMITS];
    zuar_limits lim;
    const double int_max = 2147483647.0;
    const double exact = 9007199254740992.0; /* 2^53 */
    int i;

    defaults(v);
    CHECK(zuar_limits_set(&lim, v, ZUAR_N_LIMITS) == ZUAR_OK);
    CHECK(lim.max_entries == 1e6 && lim.max_member == 1073741824.0 &&
          lim.max_total == 4294967296.0 && lim.max_ratio == 1000 &&
          lim.max_name == 4096);
    CHECK(zuar_limits_set(NULL, v, ZUAR_N_LIMITS) == ZUAR_E_ARG);
    CHECK(zuar_limits_set(&lim, NULL, ZUAR_N_LIMITS) == ZUAR_E_ARG);
    CHECK(zuar_limits_set(&lim, v, ZUAR_N_LIMITS - 1) == ZUAR_E_ARG);

    for (i = 0; i < ZUAR_N_LIMITS; i++) {
        double upper = (i == 1 || i == 2) ? exact : int_max;
        double above = (i == 1 || i == 2) ? exact + 2 : int_max + 1;

        defaults(v);
        v[i] = 1;
        CHECK(zuar_limits_set(&lim, v, ZUAR_N_LIMITS) == ZUAR_OK);
        v[i] = upper;
        CHECK(zuar_limits_set(&lim, v, ZUAR_N_LIMITS) == ZUAR_OK);
        v[i] = upper - 1;
        CHECK(zuar_limits_set(&lim, v, ZUAR_N_LIMITS) == ZUAR_OK);
        v[i] = above;
        CHECK(zuar_limits_set(&lim, v, ZUAR_N_LIMITS) == ZUAR_E_ARG);
        v[i] = 0;
        CHECK(zuar_limits_set(&lim, v, ZUAR_N_LIMITS) == ZUAR_E_ARG);
        v[i] = -1;
        CHECK(zuar_limits_set(&lim, v, ZUAR_N_LIMITS) == ZUAR_E_ARG);
        v[i] = HUGE_VAL;
        CHECK(zuar_limits_set(&lim, v, ZUAR_N_LIMITS) == ZUAR_E_ARG);
        v[i] = NAN;
        CHECK(zuar_limits_set(&lim, v, ZUAR_N_LIMITS) == ZUAR_E_ARG);
        v[i] = 1.5;
        CHECK(zuar_limits_set(&lim, v, ZUAR_N_LIMITS) ==
              (i == 3 ? ZUAR_OK : ZUAR_E_ARG));
        v[i] = 1 - DBL_EPSILON;
        CHECK(zuar_limits_set(&lim, v, ZUAR_N_LIMITS) == ZUAR_E_ARG);
    }
}

static void test_handle(const char *dir)
{
    char path[4096];
    zuar_limits lim;
    double v[ZUAR_N_LIMITS];
    zuar_handle *h;
    unsigned char head[ZUAR_SNIFF_LEN];
    size_t got = 99;
    FILE *f;

    defaults(v);
    CHECK(zuar_limits_set(&lim, v, ZUAR_N_LIMITS) == ZUAR_OK);

    /* Refused arguments. */
    CHECK(zuar_handle_new(ZUAR_SRC_MEM, NULL, ZUAR_FORMAT_NONE,
                          ZUAR_FORMAT_NONE, &lim) == NULL);
    CHECK(zuar_handle_new(ZUAR_SRC_MEM, NULL, ZUAR_FORMAT_ZIP,
                          ZUAR_FORMAT_TAR, &lim) == NULL);
    CHECK(zuar_handle_new(ZUAR_SRC_MEM, "x", ZUAR_FORMAT_ZIP,
                          ZUAR_FORMAT_ZIP, &lim) == NULL);
    CHECK(zuar_handle_new(ZUAR_SRC_PATH, NULL, ZUAR_FORMAT_ZIP,
                          ZUAR_FORMAT_ZIP, &lim) == NULL);
    CHECK(zuar_handle_new((zuar_source)7, NULL, ZUAR_FORMAT_ZIP,
                          ZUAR_FORMAT_ZIP, &lim) == NULL);
    CHECK(zuar_handle_new(ZUAR_SRC_MEM, NULL, ZUAR_FORMAT_ZIP,
                          ZUAR_FORMAT_ZIP, NULL) == NULL);
    zuar_handle_free(NULL);

    /* Memory: the check follows the bytes it is given. */
    h = zuar_handle_new(ZUAR_SRC_MEM, NULL, ZUAR_FORMAT_ZIP, ZUAR_FORMAT_ZIP,
                        &lim);
    CHECK(h != NULL);
    if (h != NULL) {
        CHECK(h->path == NULL && h->limits.max_name == 4096);
        CHECK(zuar_handle_check(h, ZIP_LOCAL, 4) == ZUAR_OK);
        CHECK(zuar_handle_check(h, CFB, 8) == ZUAR_E_CHANGED);
        CHECK(zuar_handle_check(h, NULL, 0) == ZUAR_E_CHANGED);
        CHECK(zuar_handle_check(h, NULL, 4) == ZUAR_E_ARG);
        zuar_handle_free(h);
    }
    CHECK(zuar_handle_check(NULL, ZIP_LOCAL, 4) == ZUAR_E_CLOSED);

    /* Path: reopened at each check; the path is copied. */
    snprintf(path, sizeof path, "%s/zuar-ctest.bin", dir);
    f = fopen(path, "wb");
    CHECK(f != NULL);
    if (f == NULL) {
        return;
    }
    fwrite(CFB, 1, sizeof CFB, f);
    fclose(f);

    CHECK(zuar_read_head(path, head, sizeof head, &got) == ZUAR_OK);
    CHECK(got == sizeof CFB && memcmp(head, CFB, sizeof CFB) == 0);
    CHECK(zuar_read_head(path, head, 3, &got) == ZUAR_OK && got == 3);
    CHECK(zuar_read_head(NULL, head, sizeof head, &got) == ZUAR_E_ARG &&
          got == 0);
    CHECK(zuar_read_head(path, head, sizeof head, NULL) == ZUAR_E_ARG);

    {
        char copy[4096];
        memcpy(copy, path, strlen(path) + 1);
        h = zuar_handle_new(ZUAR_SRC_PATH, copy, ZUAR_FORMAT_CFB,
                            ZUAR_FORMAT_CFB, &lim);
        memset(copy, 0, sizeof copy);
    }
    CHECK(h != NULL);
    if (h != NULL) {
        CHECK(strcmp(h->path, path) == 0);
        CHECK(zuar_handle_check(h, NULL, 0) == ZUAR_OK);
        f = fopen(path, "wb");
        if (f != NULL) {
            fwrite(ZIP_EOCD, 1, sizeof ZIP_EOCD, f);
            fclose(f);
        }
        CHECK(zuar_handle_check(h, NULL, 0) == ZUAR_E_CHANGED);
        remove(path);
        CHECK(zuar_handle_check(h, NULL, 0) == ZUAR_E_OPEN);
        zuar_handle_free(h);
    }
    CHECK(zuar_read_head(path, head, sizeof head, &got) == ZUAR_E_OPEN &&
          got == 0);
}

/* ---- The ZIP reader (zuar_zip.c) ----------------------------------------
 * Oracles: the epoch seconds of calendar dates (computed outside, with
 * Python's calendar.timegm), Unicode's mapping of code page 437, RFC 3629's
 * ill-formed sequences, and an archive written out byte by byte here from
 * APPNOTE.TXT, whose CRC-32 and raw DEFLATE stream of "hello" are the
 * published values (zlib's crc32("hello") = 0x3610a686; the fixed-Huffman
 * stream cb 48 cd c9 c9 07 00). */

static void test_dos_time(void)
{
    /* 1980-01-01 00:00:00 and 2026-12-02 00:00:00 UTC. */
    CHECK(zuar_dos_time((0 << 9) | (1 << 5) | 1, 0) == 315532800.0);
    CHECK(zuar_dos_time((46 << 9) | (12 << 5) | 2, 0) == 1796169600.0);
    /* 13:14:58: seconds are stored halved. */
    CHECK(zuar_dos_time((46 << 9) | (12 << 5) | 2, (13 << 11) | (14 << 5) | 29) ==
          1796169600.0 + 13 * 3600 + 14 * 60 + 58);
    /* Out-of-range fields normalised as Go's time.Date does: month 0 of
     * 1981 is December 1980, day 0 is the last day of the month before,
     * second 62 is 1 minute 2 seconds. */
    CHECK(zuar_dos_time((1 << 9) | (0 << 5) | 1, 0) == 344476800.0);
    CHECK(zuar_dos_time((0 << 9) | (2 << 5) | 0, 0) == 315532800.0 + 30 * 86400);
    CHECK(zuar_dos_time((0 << 9) | (1 << 5) | 1, 31) == 315532800.0 + 62);
    CHECK(zuar_dos_time((0 << 9) | (1 << 5) | 1, 31 << 11) == 315532800.0 + 31 * 3600);
}

static void test_utf8(void)
{
    char out[64];
    size_t n;
    static const unsigned char ok[] = {'a', 0xc3, 0xa9, 0xe4, 0xb8, 0x96, 0xf0, 0x9f, 0x98, 0x80};
    CHECK(zuar_utf8_valid(ok, sizeof ok));
    CHECK(zuar_utf8_valid(ok, 0));
    CHECK(!zuar_utf8_valid((const unsigned char *)"\xc3", 1));          /* cut */
    CHECK(!zuar_utf8_valid((const unsigned char *)"\xc0\x80", 2));      /* overlong */
    CHECK(!zuar_utf8_valid((const unsigned char *)"\xe0\x80\xaf", 3));  /* overlong */
    CHECK(!zuar_utf8_valid((const unsigned char *)"\xed\xa0\x80", 3));  /* surrogate */
    CHECK(!zuar_utf8_valid((const unsigned char *)"\xf4\x90\x80\x80", 4)); /* > U+10FFFF */
    CHECK(!zuar_utf8_valid((const unsigned char *)"\xff", 1));
    CHECK(!zuar_utf8_valid((const unsigned char *)"\x80", 1));

    /* CP437: 0x80 C-cedilla, 0x82 e-acute, 0xe1 sharp s, 0xff no-break
     * space, ASCII unchanged. */
    n = zuar_cp437_to_utf8((const unsigned char *)"A\x80\x82\xe1\xff", 5, out);
    CHECK(n == 9 && memcmp(out, "A\xc3\x87\xc3\xa9\xc3\x9f\xc2\xa0", 9) == 0);
    /* 0xb0, a box-drawing shade: U+2591, three bytes. */
    n = zuar_cp437_to_utf8((const unsigned char *)"\xb0", 1, out);
    CHECK(n == 3 && memcmp(out, "\xe2\x96\x91", 3) == 0);
}

static void put16(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)(v & 0xff);
    p[1] = (unsigned char)((v >> 8) & 0xff);
}

static void put32(unsigned char *p, unsigned long v)
{
    put16(p, (unsigned)(v & 0xffff));
    put16(p + 2, (unsigned)((v >> 16) & 0xffff));
}

static void test_extra_mtime(void)
{
    unsigned char x[64];
    int found = -1;
    unsigned long long ft = (1000000000ULL + 11644473600ULL) * 10000000ULL;
    int i;

    CHECK(zuar_extra_mtime(NULL, 0, &found) == 0 && found == 0);
    /* Extended timestamp (0x5455): flags 1, mtime 1e9. */
    put16(x, 0x5455);
    put16(x + 2, 5);
    x[4] = 1;
    put32(x + 5, 1000000000UL);
    CHECK(zuar_extra_mtime(x, 9, &found) == 1e9 && found == 1);
    /* Cut one byte short: not found. */
    CHECK(zuar_extra_mtime(x, 8, &found) == 0 && found == 0);
    /* NTFS (0x000a), FILETIME in 100 ns units since 1601, after the
     * timestamp: the last wins. */
    put16(x + 9, 0x000a);
    put16(x + 11, 32);
    memset(x + 13, 0, 32);
    put16(x + 17, 1);
    put16(x + 19, 24);
    for (i = 0; i < 8; i++) {
        x[21 + i] = (unsigned char)((ft >> (8 * i)) & 0xff);
    }
    put32(x + 5, 2000000000UL);
    CHECK(zuar_extra_mtime(x, 45, &found) == 1e9 && found == 1);
    CHECK(zuar_extra_mtime(x, 9, &found) == 2e9 && found == 1);
}

/* An archive of two members, "s" stored and "d" deflated, each "hello". */
static size_t build_zip(unsigned char *buf, unsigned long crc_s)
{
    static const unsigned char deflated[] = {0xcb, 0x48, 0xcd, 0xc9, 0xc9, 0x07, 0x00};
    const char *names[2] = {"s", "d"};
    const unsigned char *data[2] = {(const unsigned char *)"hello", deflated};
    size_t clen[2] = {5, sizeof deflated};
    unsigned method[2] = {0, 8};
    unsigned long crc[2];
    size_t ofs[2], at = 0, cd;
    int i;

    crc[0] = crc_s;
    crc[1] = 0x3610a686UL;
    for (i = 0; i < 2; i++) {
        ofs[i] = at;
        put32(buf + at, 0x04034b50UL);
        put16(buf + at + 4, 20);
        put16(buf + at + 6, 0);
        put16(buf + at + 8, method[i]);
        put16(buf + at + 10, 0);
        put16(buf + at + 12, 33);
        put32(buf + at + 14, crc[i]);
        put32(buf + at + 18, clen[i]);
        put32(buf + at + 22, 5);
        put16(buf + at + 26, 1);
        put16(buf + at + 28, 0);
        buf[at + 30] = (unsigned char)names[i][0];
        memcpy(buf + at + 31, data[i], clen[i]);
        at += 31 + clen[i];
    }
    cd = at;
    for (i = 0; i < 2; i++) {
        memset(buf + at, 0, 46);
        put32(buf + at, 0x02014b50UL);
        put16(buf + at + 4, 20);
        put16(buf + at + 6, 20);
        put16(buf + at + 10, method[i]);
        put16(buf + at + 14, 33);
        put32(buf + at + 16, crc[i]);
        put32(buf + at + 20, clen[i]);
        put32(buf + at + 24, 5);
        put16(buf + at + 28, 1);
        put32(buf + at + 42, ofs[i]);
        buf[at + 46] = (unsigned char)names[i][0];
        at += 47;
    }
    memset(buf + at, 0, 22);
    put32(buf + at, 0x06054b50UL);
    put16(buf + at + 8, 2);
    put16(buf + at + 10, 2);
    put32(buf + at + 12, at - cd);
    put32(buf + at + 16, cd);
    return at + 22;
}

typedef struct {
    unsigned char got[64];
    size_t n;
    size_t calls;
    size_t stop_at; /* refuse the stop_at-th call; 0: never */
} collect;

static int collect_sink(void *ctx, const unsigned char *buf, size_t n)
{
    collect *c = (collect *)ctx;
    c->calls++;
    if (c->stop_at != 0 && c->calls == c->stop_at) {
        return 1;
    }
    if (c->n + n <= sizeof c->got) {
        memcpy(c->got + c->n, buf, n);
    }
    c->n += n;
    return 0;
}

static void test_zip_read(void)
{
    unsigned char buf[512];
    double v[ZUAR_N_LIMITS];
    zuar_limits lim;
    zuar_zip *z = NULL;
    size_t len, idx = 99, k;
    uint64_t delivered;
    collect c;

    defaults(v);
    zuar_limits_set(&lim, v, ZUAR_N_LIMITS);
    len = build_zip(buf, 0x3610a686UL);
    CHECK(zuar_zip_open(&z, buf, len, NULL, &lim) == ZUAR_OK);
    if (z == NULL) {
        return;
    }
    CHECK(zuar_zip_count(z) == 2);
    CHECK(zuar_zip_entry_at(z, 2) == NULL);
    CHECK(strcmp(zuar_zip_entry_at(z, 0)->name, "s") == 0);
    CHECK(zuar_zip_entry_at(z, 1)->method == 8 && zuar_zip_entry_at(z, 1)->size == 5);
    CHECK(zuar_zip_entry_at(z, 0)->mtime == 315532800.0);
    CHECK(zuar_zip_find(z, "d", 1, &idx) == ZUAR_OK && idx == 1);
    CHECK(zuar_zip_find(z, "x", 1, &idx) == ZUAR_E_NO_MEMBER);
    for (idx = 0; idx < 2; idx++) {
        /* Every chunk size gives "hello", in pieces of that size. */
        for (k = 0; k <= 6; k++) {
            memset(&c, 0, sizeof c);
            CHECK(zuar_zip_check(z, idx) == ZUAR_OK);
            CHECK(zuar_zip_stream(z, idx, k, collect_sink, &c, &delivered) == ZUAR_OK);
            CHECK(delivered == 5 && c.n == 5 && memcmp(c.got, "hello", 5) == 0);
            if (k > 0) {
                CHECK(c.calls == (5 + k - 1) / k);
            }
        }
        /* A sink that refuses its second piece: one piece delivered. */
        memset(&c, 0, sizeof c);
        c.stop_at = 2;
        CHECK(zuar_zip_stream(z, idx, 2, collect_sink, &c, &delivered) == ZUAR_E_SINK);
        CHECK(delivered == 2 && c.n == 2);
    }
    zuar_zip_close(z);
    zuar_zip_close(NULL);

    /* A wrong CRC: every byte delivered, then ZUAR_E_CRC. */
    len = build_zip(buf, 0x3610a687UL);
    z = NULL;
    CHECK(zuar_zip_open(&z, buf, len, NULL, &lim) == ZUAR_OK);
    if (z != NULL) {
        memset(&c, 0, sizeof c);
        CHECK(zuar_zip_stream(z, 0, 0, collect_sink, &c, &delivered) == ZUAR_E_CRC);
        CHECK(delivered == 5 && c.n == 5);
        zuar_zip_close(z);
    }

    /* max_entries 1 against two members: refused at open. */
    v[0] = 1;
    zuar_limits_set(&lim, v, ZUAR_N_LIMITS);
    len = build_zip(buf, 0x3610a686UL);
    z = NULL;
    CHECK(zuar_zip_open(&z, buf, len, NULL, &lim) == ZUAR_E_LIMIT_ENTRIES && z == NULL);
    defaults(v);
    v[1] = 4; /* max_member 4 against 5 bytes: refused at the check */
    zuar_limits_set(&lim, v, ZUAR_N_LIMITS);
    CHECK(zuar_zip_open(&z, buf, len, NULL, &lim) == ZUAR_OK);
    if (z != NULL) {
        CHECK(zuar_zip_check(z, 0) == ZUAR_E_LIMIT_MEMBER);
        zuar_zip_close(z);
    }

    /* Not a ZIP, and every cut of this one: refused, never a crash. */
    defaults(v);
    zuar_limits_set(&lim, v, ZUAR_N_LIMITS);
    z = NULL;
    CHECK(zuar_zip_open(&z, (const unsigned char *)"not a zip", 9, NULL, &lim) == ZUAR_E_MALFORMED);
    for (k = 0; k < len; k++) {
        z = NULL;
        CHECK(zuar_zip_open(&z, buf, k, NULL, &lim) != ZUAR_OK && z == NULL);
    }

    CHECK(strcmp(zuar_zip_miniz_version(), zuar_zip_miniz_header_version()) == 0);
}

int main(void)
{
    const char *dir = getenv("TMPDIR");
    if (dir == NULL || dir[0] == '\0') {
        dir = "/tmp";
    }
    test_detect();
    test_limits();
    test_handle(dir);
    test_dos_time();
    test_utf8();
    test_extra_mtime();
    test_zip_read();
    printf("zuar_ctest: %d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
