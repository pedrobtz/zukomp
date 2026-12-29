/* C tests of the R-free core. Oracles: the magic numbers as the
 * specifications state them (written out here, not taken from the core),
 * and the documented ranges of the limits. Exit status 0 when every check
 * passes; each failure prints its line. */
/* symlink() and lstat() are POSIX, not C99: glibc declares them under
 * -std=c99 only with this, as src/core does (macOS declares them anyway). */
#define _POSIX_C_SOURCE 200809L
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "zuar_cfb.h"
#include "zuar_codec.h"
#include "zuar_core.h"
#include "zuar_path.h"
#include "zuar_tar.h"
#include "zuar_tarw.h"
#include "zuar_zip.h"
#include "zuar_zipw.h"

#include <zukomp.h>

#if !defined(_WIN32)
#include <sys/stat.h>
#include <unistd.h>
#endif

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
    unsigned char got[256];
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
        /* One that refuses the last, short piece (#37): 2 + 2 delivered,
         * the fifth byte not, and the refusal is ZUAR_E_SINK. */
        memset(&c, 0, sizeof c);
        c.stop_at = 3;
        CHECK(zuar_zip_stream(z, idx, 2, collect_sink, &c, &delivered) == ZUAR_E_SINK);
        CHECK(delivered == 4 && c.n == 4 && c.calls == 3);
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

/* ---- Stage 4: the Compound File reader --------------------------------- */

/* A version 3 Compound File, laid out by hand from [MS-CFB] 2.2-2.6: the
 * header, then sector 0 the FAT, 1 the directory, 2 the mini-FAT, 3 the
 * mini stream. The root's children are "s" (5 bytes, "hello", mini sector
 * 0) and its right sibling "t" (70 bytes, mini sectors 1 and 2). */
static void put_name(unsigned char *e, const char *name)
{
    size_t i, n = strlen(name);
    for (i = 0; i < n; i++) {
        e[2 * i] = (unsigned char)name[i];
    }
    put16(e + 0x40, (unsigned)(2 * n + 2));
}

static void put_entry(unsigned char *e, const char *name, int type,
                      unsigned long left, unsigned long right,
                      unsigned long child, unsigned long start,
                      unsigned long size)
{
    memset(e, 0, 128);
    put_name(e, name);
    e[0x42] = (unsigned char)type;
    e[0x43] = 1;
    put32(e + 0x44, left);
    put32(e + 0x48, right);
    put32(e + 0x4C, child);
    put32(e + 0x74, start);
    put32(e + 0x78, size);
}

#define CFB_LEN (512 * 5)

static void build_cfb(unsigned char *buf)
{
    static const unsigned char sig[8] = {0xd0, 0xcf, 0x11, 0xe0,
                                         0xa1, 0xb1, 0x1a, 0xe1};
    unsigned char *fat = buf + 512, *dir = buf + 1024, *minifat = buf + 1536,
                  *mini = buf + 2048;
    size_t i;

    memset(buf, 0, CFB_LEN);
    memcpy(buf, sig, 8);
    put16(buf + 0x18, 0x3E);
    put16(buf + 0x1A, 3);
    put16(buf + 0x1C, 0xFFFE);
    put16(buf + 0x1E, 9);
    put16(buf + 0x20, 6);
    put32(buf + 0x2C, 1);          /* FAT sectors */
    put32(buf + 0x30, 1);          /* first directory sector */
    put32(buf + 0x38, 4096);       /* mini stream cutoff */
    put32(buf + 0x3C, 2);          /* first mini-FAT sector */
    put32(buf + 0x40, 1);
    put32(buf + 0x44, 0xFFFFFFFEUL); /* no DIFAT sector */
    for (i = 0; i < 109; i++) {
        put32(buf + 0x4C + 4 * i, i == 0 ? 0 : 0xFFFFFFFFUL);
    }
    for (i = 0; i < 128; i++) {
        put32(fat + 4 * i, 0xFFFFFFFFUL);
        put32(minifat + 4 * i, 0xFFFFFFFFUL);
    }
    put32(fat, 0xFFFFFFFDUL); /* FATSECT */
    put32(fat + 4, 0xFFFFFFFEUL);
    put32(fat + 8, 0xFFFFFFFEUL);
    put32(fat + 12, 0xFFFFFFFEUL);
    put32(minifat, 0xFFFFFFFEUL);
    put32(minifat + 4, 2);
    put32(minifat + 8, 0xFFFFFFFEUL);
    put_entry(dir, "Root Entry", 5, 0xFFFFFFFFUL, 0xFFFFFFFFUL, 1, 3, 192);
    put_entry(dir + 128, "s", 2, 0xFFFFFFFFUL, 2, 0xFFFFFFFFUL, 0, 5);
    put_entry(dir + 256, "t", 2, 0xFFFFFFFFUL, 0xFFFFFFFFUL, 0xFFFFFFFFUL, 1,
              70);
    put_entry(dir + 384, "", 0, 0xFFFFFFFFUL, 0xFFFFFFFFUL, 0xFFFFFFFFUL, 0,
              0);
    put16(dir + 384 + 0x40, 0);
    memcpy(mini, "hello", 5);
    for (i = 0; i < 70; i++) {
        mini[64 + i] = (unsigned char)i;
    }
}

static void test_cfb_read(const char *tmp)
{
    unsigned char buf[CFB_LEN], t[70];
    double v[ZUAR_N_LIMITS];
    zuar_limits lim;
    zuar_cfb *c = NULL, *p = NULL;
    size_t idx = 99, k;
    uint64_t delivered = 7;
    collect got;
    char path[1024];
    FILE *f;

    for (k = 0; k < 70; k++) {
        t[k] = (unsigned char)k;
    }
    defaults(v);
    zuar_limits_set(&lim, v, ZUAR_N_LIMITS);
    build_cfb(buf);
    CHECK(zuar_cfb_open(&c, buf, CFB_LEN, NULL, &lim) == ZUAR_OK);
    if (c == NULL) {
        return;
    }
    CHECK(zuar_cfb_version(c) == 3);
    CHECK(zuar_cfb_count(c) == 2);
    CHECK(zuar_cfb_entry_at(c, 2) == NULL);
    CHECK(strcmp(zuar_cfb_entry_at(c, 0)->name, "Root Entry/s") == 0);
    CHECK(zuar_cfb_entry_at(c, 0)->name_len == 12);
    CHECK(zuar_cfb_entry_at(c, 1)->size == 70);
    CHECK(zuar_cfb_entry_at(c, 1)->type == ZUAR_TYPE_FILE);
    CHECK(!zuar_cfb_entry_at(c, 1)->has_mtime);
    CHECK(zuar_cfb_find(c, "Root Entry/t", 12, &idx) == ZUAR_OK && idx == 1);
    CHECK(zuar_cfb_find(c, "Root Entry/T", 12, &idx) == ZUAR_E_NO_MEMBER);
    CHECK(zuar_cfb_find(c, "t", 1, &idx) == ZUAR_E_NO_MEMBER);
    for (k = 0; k <= 6; k++) {
        memset(&got, 0, sizeof got);
        CHECK(zuar_cfb_check(c, 0) == ZUAR_OK);
        CHECK(zuar_cfb_stream(c, 0, k, collect_sink, &got, &delivered) == ZUAR_OK);
        CHECK(delivered == 5 && got.n == 5 && memcmp(got.got, "hello", 5) == 0);
        if (k > 0) {
            CHECK(got.calls == (5 + k - 1) / k);
        }
    }
    for (k = 0; k <= 71; k += 7) {
        memset(&got, 0, sizeof got);
        CHECK(zuar_cfb_stream(c, 1, k, collect_sink, &got, &delivered) == ZUAR_OK);
        CHECK(delivered == 70 && got.n == 70 && memcmp(got.got, t, 70) == 0);
    }
    /* A sink that refuses its second piece: one piece delivered. */
    memset(&got, 0, sizeof got);
    got.stop_at = 2;
    CHECK(zuar_cfb_stream(c, 1, 10, collect_sink, &got, &delivered) == ZUAR_E_SINK);
    CHECK(delivered == 10 && got.n == 10);
    /* With no chunk each run goes straight to the sink, and one refused
     * delivers nothing; with chunks of 30 the last, short piece (10 of
     * 70 bytes) goes over at the end, and refusing it leaves 60 (#37). */
    memset(&got, 0, sizeof got);
    got.stop_at = 1;
    CHECK(zuar_cfb_stream(c, 1, 0, collect_sink, &got, &delivered) == ZUAR_E_SINK);
    CHECK(delivered == 0 && got.n == 0);
    memset(&got, 0, sizeof got);
    got.stop_at = 3;
    CHECK(zuar_cfb_stream(c, 1, 30, collect_sink, &got, &delivered) == ZUAR_E_SINK);
    CHECK(delivered == 60 && got.n == 60 && got.calls == 3);
    /* Arguments. */
    CHECK(zuar_cfb_stream(c, 2, 0, collect_sink, &got, &delivered) == ZUAR_E_ARG);
    CHECK(zuar_cfb_stream(c, 0, 0, NULL, &got, &delivered) == ZUAR_E_ARG);
    CHECK(zuar_cfb_stream(NULL, 0, 0, collect_sink, &got, &delivered) == ZUAR_E_ARG);
    CHECK(zuar_cfb_stream(c, 0, 0, collect_sink, &got, NULL) == ZUAR_E_ARG);
    CHECK(zuar_cfb_check(c, 2) == ZUAR_E_ARG && zuar_cfb_check(NULL, 0) == ZUAR_E_ARG);
    CHECK(zuar_cfb_find(NULL, "x", 1, &idx) == ZUAR_E_ARG);
    CHECK(zuar_cfb_find(c, NULL, 1, &idx) == ZUAR_E_ARG);
    CHECK(zuar_cfb_find(c, "x", 1, NULL) == ZUAR_E_ARG);
    CHECK(zuar_cfb_count(NULL) == 0 && zuar_cfb_entry_at(NULL, 0) == NULL);
    CHECK(zuar_cfb_version(NULL) == 0);

    /* The path route reads the same. */
    snprintf(path, sizeof path, "%s/zuar_ctest_%ld.cfb", tmp, (long)getpid());
    f = fopen(path, "wb");
    CHECK(f != NULL);
    if (f != NULL) {
        CHECK(fwrite(buf, 1, CFB_LEN, f) == CFB_LEN);
        fclose(f);
        CHECK(zuar_cfb_open(&p, NULL, 0, path, &lim) == ZUAR_OK);
        if (p != NULL) {
            CHECK(zuar_cfb_count(p) == 2);
            memset(&got, 0, sizeof got);
            CHECK(zuar_cfb_stream(p, 1, 0, collect_sink, &got, &delivered) == ZUAR_OK);
            CHECK(got.n == 70 && memcmp(got.got, t, 70) == 0);
            zuar_cfb_close(p);
        }
        remove(path);
        p = NULL;
        CHECK(zuar_cfb_open(&p, NULL, 0, path, &lim) == ZUAR_E_OPEN && p == NULL);
    }
    zuar_cfb_close(c);
    zuar_cfb_close(NULL);

    CHECK(zuar_cfb_open(NULL, buf, CFB_LEN, NULL, &lim) == ZUAR_E_ARG);
    CHECK(zuar_cfb_open(&c, buf, CFB_LEN, NULL, NULL) == ZUAR_E_ARG && c == NULL);
    CHECK(zuar_cfb_open(&c, NULL, 5, NULL, &lim) == ZUAR_E_ARG);
    CHECK(zuar_cfb_open(&c, NULL, 0, NULL, &lim) == ZUAR_E_MALFORMED);

    /* Every cut of the file is refused at open: the mini stream's sector
     * is the last. */
    for (k = 0; k < CFB_LEN; k++) {
        c = NULL;
        CHECK(zuar_cfb_open(&c, buf, k, NULL, &lim) == ZUAR_E_MALFORMED && c == NULL);
    }

    /* Limits at open: max_entries 1 and 2, max_name 11 and 12 (bytes of
     * "Root Entry/s"), max_total 74 and 75; max_member 69 and 70. */
    v[0] = 1;
    zuar_limits_set(&lim, v, ZUAR_N_LIMITS);
    CHECK(zuar_cfb_open(&c, buf, CFB_LEN, NULL, &lim) == ZUAR_E_LIMIT_ENTRIES);
    v[0] = 2;
    zuar_limits_set(&lim, v, ZUAR_N_LIMITS);
    CHECK(zuar_cfb_open(&c, buf, CFB_LEN, NULL, &lim) == ZUAR_OK);
    zuar_cfb_close(c);
    defaults(v);
    v[4] = 11;
    zuar_limits_set(&lim, v, ZUAR_N_LIMITS);
    CHECK(zuar_cfb_open(&c, buf, CFB_LEN, NULL, &lim) == ZUAR_E_LIMIT_NAME);
    v[4] = 12;
    zuar_limits_set(&lim, v, ZUAR_N_LIMITS);
    CHECK(zuar_cfb_open(&c, buf, CFB_LEN, NULL, &lim) == ZUAR_OK);
    zuar_cfb_close(c);
    defaults(v);
    v[2] = 74;
    zuar_limits_set(&lim, v, ZUAR_N_LIMITS);
    CHECK(zuar_cfb_open(&c, buf, CFB_LEN, NULL, &lim) == ZUAR_E_LIMIT_TOTAL);
    v[2] = 75;
    zuar_limits_set(&lim, v, ZUAR_N_LIMITS);
    CHECK(zuar_cfb_open(&c, buf, CFB_LEN, NULL, &lim) == ZUAR_OK);
    zuar_cfb_close(c);
    defaults(v);
    v[1] = 69;
    zuar_limits_set(&lim, v, ZUAR_N_LIMITS);
    CHECK(zuar_cfb_open(&c, buf, CFB_LEN, NULL, &lim) == ZUAR_OK);
    if (c != NULL) {
        CHECK(zuar_cfb_check(c, 0) == ZUAR_OK);
        CHECK(zuar_cfb_check(c, 1) == ZUAR_E_LIMIT_MEMBER);
        CHECK(zuar_cfb_stream(c, 1, 0, collect_sink, &got, &delivered) == ZUAR_E_LIMIT_MEMBER);
        CHECK(delivered == 0);
        zuar_cfb_close(c);
    }
    defaults(v);
    zuar_limits_set(&lim, v, ZUAR_N_LIMITS);

    /* Names: "S" beside "s" is one name, case-insensitively. */
    build_cfb(buf);
    put_name(buf + 1024 + 256, "S");
    CHECK(zuar_cfb_open(&c, buf, CFB_LEN, NULL, &lim) == ZUAR_OK);
    if (c != NULL) {
        CHECK(zuar_cfb_find(c, "Root Entry/s", 12, &idx) == ZUAR_E_DUPLICATE);
        CHECK(zuar_cfb_find(c, "Root Entry/S", 12, &idx) == ZUAR_E_DUPLICATE);
        zuar_cfb_close(c);
    }
    /* An empty name, a name length past 64 or odd, a NUL or "/" in it. */
    build_cfb(buf);
    put16(buf + 1024 + 128 + 0x40, 2);
    CHECK(zuar_cfb_open(&c, buf, CFB_LEN, NULL, &lim) == ZUAR_E_NAME);
    put16(buf + 1024 + 128 + 0x40, 66);
    CHECK(zuar_cfb_open(&c, buf, CFB_LEN, NULL, &lim) == ZUAR_E_MALFORMED);
    put16(buf + 1024 + 128 + 0x40, 5);
    CHECK(zuar_cfb_open(&c, buf, CFB_LEN, NULL, &lim) == ZUAR_E_MALFORMED);
    build_cfb(buf);
    put_name(buf + 1024 + 128, "a/b");
    CHECK(zuar_cfb_open(&c, buf, CFB_LEN, NULL, &lim) == ZUAR_E_NAME);
    put_name(buf + 1024, "Root/");
    CHECK(zuar_cfb_open(&c, buf, CFB_LEN, NULL, &lim) == ZUAR_E_NAME);
    /* The root entry's chain shorter than its size says. */
    build_cfb(buf);
    put32(buf + 1024 + 0x78, 600);
    CHECK(zuar_cfb_open(&c, buf, CFB_LEN, NULL, &lim) == ZUAR_E_MALFORMED);
    /* "t" chained past the mini-FAT's entries, and to a mini sector that
     * is past the mini stream: refused when read, s still reads. */
    build_cfb(buf);
    put32(buf + 1536 + 4, 1000);
    CHECK(zuar_cfb_open(&c, buf, CFB_LEN, NULL, &lim) == ZUAR_OK);
    if (c != NULL) {
        CHECK(zuar_cfb_stream(c, 1, 0, collect_sink, &got, &delivered) == ZUAR_E_MALFORMED);
        CHECK(delivered == 0);
        memset(&got, 0, sizeof got);
        CHECK(zuar_cfb_stream(c, 0, 0, collect_sink, &got, &delivered) == ZUAR_OK);
        zuar_cfb_close(c);
    }
    build_cfb(buf);
    put32(buf + 1024 + 256 + 0x74, 200);
    CHECK(zuar_cfb_open(&c, buf, CFB_LEN, NULL, &lim) == ZUAR_OK);
    if (c != NULL) {
        CHECK(zuar_cfb_stream(c, 1, 0, collect_sink, &got, &delivered) == ZUAR_E_MALFORMED);
        zuar_cfb_close(c);
    }
    /* A stream entry's child id is not followed; an unused entry in the
     * tree is malformed. */
    build_cfb(buf);
    put32(buf + 1024 + 128 + 0x4C, 3);
    CHECK(zuar_cfb_open(&c, buf, CFB_LEN, NULL, &lim) == ZUAR_OK);
    zuar_cfb_close(c);
    put32(buf + 1024 + 256 + 0x48, 3);
    CHECK(zuar_cfb_open(&c, buf, CFB_LEN, NULL, &lim) == ZUAR_E_MALFORMED);
}

static void test_cfb_helpers(void)
{
    /* UTF-16LE to UTF-8: one, two, three and four bytes; an unpaired high
     * surrogate (followed by an ASCII unit, and last), and an unpaired low
     * one, each U+FFFD as Python's "replace" gives. */
    static const unsigned char in[] = {
        'A', 0x00, 0xE9, 0x00, 0x13, 0x27, 0x3D, 0xD8, 0x11, 0xDD,
        0x3D, 0xD8, 'B', 0x00, 0x11, 0xDD, 0x3D, 0xD8};
    static const char want[] = "A\xC3\xA9\xE2\x9C\x93\xF0\x9F\x94\x91"
                               "\xEF\xBF\xBD" "B" "\xEF\xBF\xBD"
                               "\xEF\xBF\xBD";
    char out[64];
    size_t n = zuar_utf16le_to_utf8(in, sizeof in / 2, out);

    CHECK(n == sizeof want - 1 && memcmp(out, want, n) == 0);
    CHECK(zuar_utf16le_to_utf8(in, 0, out) == 0);
    /* FILETIME: the epoch, a tick past it, 1601, and a whole second. */
    CHECK(zuar_filetime(116444736000000000ULL) == 0.0);
    CHECK(fabs(zuar_filetime(116444736000000001ULL) - 1e-7) < 1e-12);
    CHECK(zuar_filetime(0) == -11644473600.0);
    CHECK(zuar_filetime(116444736000000000ULL + 17649552960000000ULL) ==
          1764955296.0);
}

/* ---- Stage 3: member paths, the file system, the writer ---------------- */

typedef struct {
    const char *in;
    int windows;
    zuar_status status;
    zuar_path_reason why;
    const char *out;
} path_case;

/* The rules of design section 6, one row per rule and its near misses. */
static void test_path_clean(void)
{
    static const path_case cases[] = {
        {"a.txt", 0, ZUAR_OK, ZUAR_PATH_OK, "a.txt"},
        {"a/b/c.txt", 0, ZUAR_OK, ZUAR_PATH_OK, "a/b/c.txt"},
        {"a//b", 0, ZUAR_OK, ZUAR_PATH_OK, "a/b"},
        {"./a/./b/", 0, ZUAR_OK, ZUAR_PATH_OK, "a/b"},
        {"dir/", 0, ZUAR_OK, ZUAR_PATH_OK, "dir"},
        {"..a/b..", 0, ZUAR_OK, ZUAR_PATH_OK, "..a/b.."},
        {"...", 0, ZUAR_OK, ZUAR_PATH_OK, "..."},
        {"", 0, ZUAR_E_PATH, ZUAR_PATH_EMPTY, ""},
        {"./", 0, ZUAR_E_PATH, ZUAR_PATH_EMPTY, ""},
        {"/", 0, ZUAR_E_PATH, ZUAR_PATH_ABSOLUTE, ""},
        {"/etc/passwd", 0, ZUAR_E_PATH, ZUAR_PATH_ABSOLUTE, ""},
        {"..", 0, ZUAR_E_PATH, ZUAR_PATH_DOTDOT, ""},
        {"../a", 0, ZUAR_E_PATH, ZUAR_PATH_DOTDOT, ""},
        {"a/../b", 0, ZUAR_E_PATH, ZUAR_PATH_DOTDOT, ""},
        {"a/..", 0, ZUAR_E_PATH, ZUAR_PATH_DOTDOT, ""},
        {"C:/a", 0, ZUAR_E_PATH, ZUAR_PATH_COLON, ""},
        {"C:a", 0, ZUAR_E_PATH, ZUAR_PATH_COLON, ""},
        {"a:b", 0, ZUAR_E_PATH, ZUAR_PATH_COLON, ""},
        {"a\\b", 0, ZUAR_E_PATH, ZUAR_PATH_BACKSLASH, ""},
        {"..\\a", 0, ZUAR_E_PATH, ZUAR_PATH_BACKSLASH, ""},
        {"aux.c", 0, ZUAR_OK, ZUAR_PATH_OK, "aux.c"},
        {"aux.c", 1, ZUAR_E_PATH, ZUAR_PATH_RESERVED, ""},
        {"d/CON", 1, ZUAR_E_PATH, ZUAR_PATH_RESERVED, ""},
        {"Com1.txt", 1, ZUAR_E_PATH, ZUAR_PATH_RESERVED, ""},
        {"lpt9", 1, ZUAR_E_PATH, ZUAR_PATH_RESERVED, ""},
        {"nul .txt", 1, ZUAR_E_PATH, ZUAR_PATH_RESERVED, ""},
        {"conin$", 1, ZUAR_E_PATH, ZUAR_PATH_RESERVED, ""},
        {"com0", 1, ZUAR_OK, ZUAR_PATH_OK, "com0"},
        {"com10", 1, ZUAR_OK, ZUAR_PATH_OK, "com10"},
        {"console", 1, ZUAR_OK, ZUAR_PATH_OK, "console"},
        {"a./b", 1, ZUAR_E_PATH, ZUAR_PATH_TRAILING, ""},
        {"a /b", 1, ZUAR_E_PATH, ZUAR_PATH_TRAILING, ""},
        {"a./b", 0, ZUAR_OK, ZUAR_PATH_OK, "a./b"},
        {"a /b", 0, ZUAR_OK, ZUAR_PATH_OK, "a /b"},
    };
    char out[64];
    size_t n = 99;
    zuar_path_reason why = ZUAR_PATH_OK;

    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        const path_case *t = &cases[i];
        zuar_status st = zuar_path_clean(t->in, strlen(t->in), t->windows,
                                         out, &n, &why);
        CHECK(st == t->status);
        CHECK(why == t->why);
        CHECK(strcmp(out, t->out) == 0);
        CHECK(n == strlen(t->out));
        if (st != t->status || why != t->why || strcmp(out, t->out) != 0) {
            fprintf(stderr, "  path case %u: \"%s\"\n", (unsigned)i, t->in);
        }
    }
    /* A NUL byte inside the length given. */
    CHECK(zuar_path_clean("a\0b", 3, 0, out, &n, &why) == ZUAR_E_PATH &&
          why == ZUAR_PATH_NUL);
    CHECK(zuar_path_clean(NULL, 0, 0, out, &n, &why) == ZUAR_E_PATH &&
          why == ZUAR_PATH_EMPTY);
    CHECK(zuar_path_clean(NULL, 1, 0, out, &n, &why) == ZUAR_E_ARG);
    CHECK(zuar_path_clean("a", 1, 0, NULL, &n, &why) == ZUAR_E_ARG);
}

/* The two layouts miniz writes wrong, and their neighbours. */
static void test_zipw_rules(void)
{
    const uint64_t M = ZUAR_ZIP_MAX32;
    uint64_t sizes[3] = {10, 20, 30};
    size_t lens[3] = {1, 1, 1};

    CHECK(zuar_zipw_entry_ok(0, M - 1, M - 1, M - 1));
    CHECK(!zuar_zipw_entry_ok(0, M, 10, 0));
    CHECK(!zuar_zipw_entry_ok(0, 10, M, 0));
    CHECK(!zuar_zipw_entry_ok(0, 10, 10, M));
    CHECK(zuar_zipw_entry_ok(1, M - 1, M - 1, M + 5));
    CHECK(!zuar_zipw_entry_ok(1, M - 1, M, 0));
    CHECK(zuar_zipw_entry_ok(1, M, 10, M - 1));
    CHECK(!zuar_zipw_entry_ok(1, M, 10, M));
    CHECK(zuar_zipw_entry_ok(1, M, M, M));
    CHECK(zuar_zipw_entry_ok(1, M + 1, M + 2, M + 3));

    CHECK(zuar_zipw_bound(100, 0) == 100);
    CHECK(zuar_zipw_bound(100, 1) > 100);
    CHECK(zuar_zipw_bound(UINT64_MAX, 1) == UINT64_MAX);

    CHECK(!zuar_zipw_needs_zip64(3, sizes, lens, 1));
    CHECK(!zuar_zipw_needs_zip64(0, NULL, NULL, 1));
    sizes[1] = M - 1;
    CHECK(zuar_zipw_needs_zip64(3, sizes, lens, 0)); /* the total */
    sizes[1] = M;
    CHECK(zuar_zipw_needs_zip64(3, sizes, lens, 0));
    sizes[1] = 20;
    /* Counts: 0xFFFE members need no ZIP64, 0xFFFF do. */
    {
        uint64_t *z = calloc(0x10000, sizeof *z);
        size_t *l = calloc(0x10000, sizeof *l);
        if (z != NULL && l != NULL) {
            CHECK(!zuar_zipw_needs_zip64(0xFFFE, z, l, 1));
            CHECK(zuar_zipw_needs_zip64(0xFFFF, z, l, 1));
            CHECK(zuar_zipw_needs_zip64(0x10000, z, l, 1));
        }
        free(z);
        free(l);
    }
}

static int write_file(const char *path, const char *data, size_t n)
{
    FILE *f = fopen(path, "wb");
    int ok;
    if (f == NULL) {
        return 0;
    }
    ok = fwrite(data, 1, n, f) == n;
    return fclose(f) == 0 && ok;
}

static char *tmp_path(const char *dir, const char *name)
{
    char *p = zuar_path_join(dir, name, strlen(name));
    return p;
}

/* The writer, read back by the reader: names, order, methods, times,
 * bytes; then each failure it reports. */
static void test_zip_write(const char *dir)
{
    static const char text[] = "zuarchive writes this line, and this line, "
                               "and this line again.\n";
    char *src = tmp_path(dir, "zuar_ctest_src.txt");
    char *arc = tmp_path(dir, "zuar_ctest_out.zip");
    char *missing = tmp_path(dir, "zuar_ctest_missing.txt");
    double v[ZUAR_N_LIMITS];
    zuar_limits lim;
    zuar_zipw *w = NULL;
    zuar_zip *z = NULL;
    uint64_t delivered;
    collect c;

    if (src == NULL || arc == NULL || missing == NULL) {
        CHECK(0);
        goto done;
    }
    remove(missing);
    CHECK(write_file(src, text, sizeof text - 1));
    defaults(v);
    zuar_limits_set(&lim, v, ZUAR_N_LIMITS);

    for (int zip64 = 0; zip64 <= 1; zip64++) {
        CHECK(zuar_zipw_open(&w, arc, zip64, NULL, NULL) == ZUAR_OK);
        if (w == NULL) {
            goto done;
        }
        CHECK(zuar_zipw_add(w, "b/deflated.txt", 14, src, sizeof text - 1,
                            ZUAR_ZIPW_FIXED_TIME, 1) == ZUAR_OK);
        CHECK(zuar_zipw_add(w, "a.txt", 5, src, sizeof text - 1,
                            1700000001.0, 0) == ZUAR_OK);
        CHECK(zuar_zipw_finish(w) == ZUAR_OK);
        zuar_zipw_close(w);
        w = NULL;

        z = NULL;
        CHECK(zuar_zip_open(&z, NULL, 0, arc, &lim) == ZUAR_OK);
        if (z == NULL) {
            goto done;
        }
        CHECK(zuar_zip_count(z) == 2);
        CHECK(strcmp(zuar_zip_entry_at(z, 0)->name, "b/deflated.txt") == 0);
        CHECK(strcmp(zuar_zip_entry_at(z, 1)->name, "a.txt") == 0);
        CHECK(zuar_zip_entry_at(z, 0)->method == 8);
        CHECK(zuar_zip_entry_at(z, 1)->method == 0);
        CHECK(zuar_zip_entry_at(z, 0)->mtime == 315532800.0);
        /* MS-DOS time holds even seconds: ...01 is stored as ...00. */
        CHECK(zuar_zip_entry_at(z, 1)->mtime == 1700000000.0);
        for (size_t i = 0; i < 2; i++) {
            memset(&c, 0, sizeof c);
            CHECK(zuar_zip_stream(z, i, 0, collect_sink, &c, &delivered) ==
                  ZUAR_OK);
            CHECK(c.n == sizeof text - 1 &&
                  memcmp(c.got, text, sizeof text - 1) == 0);
        }
        zuar_zip_close(z);
        z = NULL;
    }

    /* An empty archive: the end record alone. */
    CHECK(zuar_zipw_open(&w, arc, 0, NULL, NULL) == ZUAR_OK);
    CHECK(zuar_zipw_finish(w) == ZUAR_OK);
    zuar_zipw_close(w);
    w = NULL;
    CHECK(zuar_zip_open(&z, NULL, 0, arc, &lim) == ZUAR_OK);
    if (z != NULL) {
        CHECK(zuar_zip_count(z) == 0);
        zuar_zip_close(z);
        z = NULL;
    }

    /* What add() refuses. */
    CHECK(zuar_zipw_open(&w, arc, 0, NULL, NULL) == ZUAR_OK);
    if (w != NULL) {
        CHECK(zuar_zipw_add(w, "m", 1, missing, 0, ZUAR_ZIPW_FIXED_TIME, 0) ==
              ZUAR_E_OPEN);
        /* The file is longer, or shorter, than the size given. */
        CHECK(zuar_zipw_add(w, "s", 1, src, sizeof text - 2,
                            ZUAR_ZIPW_FIXED_TIME, 0) == ZUAR_E_READ);
        CHECK(zuar_zipw_add(w, "l", 1, src, sizeof text,
                            ZUAR_ZIPW_FIXED_TIME, 1) == ZUAR_E_READ);
        CHECK(zuar_zipw_add(w, "t", 1, src, sizeof text - 1, 1.5, 0) ==
              ZUAR_E_UNWRITABLE);
        CHECK(zuar_zipw_add(w, "t", 1, src, sizeof text - 1, 4354819200.0,
                            0) == ZUAR_E_UNWRITABLE);
        CHECK(zuar_zipw_add(w, "a\0b", 3, src, 1, ZUAR_ZIPW_FIXED_TIME, 0) ==
              ZUAR_E_ARG);
        CHECK(zuar_zipw_add(w, "", 0, src, 1, ZUAR_ZIPW_FIXED_TIME, 0) ==
              ZUAR_E_ARG);
        zuar_zipw_close(w);
        w = NULL;
    }
    CHECK(zuar_zipw_open(&w, missing, 0, NULL, NULL) == ZUAR_OK);
    zuar_zipw_close(w); /* closed unfinished: nothing leaks */
    w = NULL;
    remove(missing);
    {
        char *bad = tmp_path(missing, "x.zip"); /* under a missing directory */
        CHECK(bad != NULL &&
              zuar_zipw_open(&w, bad, 0, NULL, NULL) == ZUAR_E_WRITE &&
              w == NULL);
        free(bad);
    }
    CHECK(zuar_zipw_finish(NULL) == ZUAR_E_ARG);
    zuar_zipw_close(NULL);

done:
    if (src != NULL) {
        remove(src);
    }
    if (arc != NULL) {
        remove(arc);
    }
    free(src);
    free(arc);
    free(missing);
}

/* Directories one component at a time; files created exclusively. */
static void test_fs(const char *dir)
{
    char *root = tmp_path(dir, "zuar_ctest_root");
    char *file = NULL, *nested = NULL;
    FILE *f = NULL;

    if (root == NULL) {
        CHECK(0);
        return;
    }
    file = zuar_path_join(root, "a/b/c.txt", 9);
    nested = zuar_path_join(root, "a/b/c.txt/d", 11);
    /* The root itself, made the way a member directory is. */
    CHECK(zuar_fs_mkdirs(dir, "zuar_ctest_root", 15, 1) == ZUAR_OK);
    CHECK(zuar_fs_mkdirs(root, "a/b/c.txt", 9, 0) == ZUAR_OK);
    CHECK(zuar_fs_mkdirs(root, "a/b", 3, 1) == ZUAR_OK); /* again: fine */
    CHECK(zuar_fs_create(file, &f) == ZUAR_OK && f != NULL);
    if (f != NULL) {
        fclose(f);
        f = NULL;
    }
    CHECK(zuar_fs_create(file, &f) == ZUAR_E_EXISTS && f == NULL);
    /* A file where a directory must go. */
    CHECK(zuar_fs_mkdirs(root, "a/b/c.txt/d", 11, 0) == ZUAR_E_EXISTS);
    CHECK(zuar_fs_mkdirs(root, "a/b/c.txt", 9, 1) == ZUAR_E_EXISTS);
    CHECK(zuar_fs_create(nested, &f) == ZUAR_E_EXISTS);
    CHECK(zuar_fs_create(NULL, &f) == ZUAR_E_ARG);
    CHECK(zuar_fs_mkdirs(NULL, "a", 1, 1) == ZUAR_E_ARG);
#if !defined(_WIN32)
    {
        /* A symbolic link among the directories is not followed. */
        char *link = zuar_path_join(root, "link", 4);
        char *through = zuar_path_join(root, "link/x", 6);
        if (link != NULL && symlink(dir, link) == 0) {
            CHECK(zuar_fs_mkdirs(root, "link/x", 6, 0) == ZUAR_E_EXISTS);
            CHECK(zuar_fs_create(link, &f) == ZUAR_E_EXISTS);
            remove(link);
        }
        free(link);
        free(through);
    }
    {
        /* zuar_fs_symlink() and what each failure is called (#40): a link
         * made and read back, one where anything is already EXISTS, and in
         * a directory the process may not write to, the three helpers all
         * ZUAR_E_WRITE (not EXISTS, which would say the archive was at
         * fault). Root writes anywhere, so that part is skipped for it. */
        char *s = zuar_path_join(root, "a/s", 3);
        char *ro = zuar_path_join(root, "ro", 2);
        char *ro_file = zuar_path_join(root, "ro/f", 4);
        char got[16];
        ssize_t n;
        CHECK(zuar_fs_symlink(root, "a/s", 3, "b", 1, 1) == ZUAR_OK);
        n = s != NULL ? readlink(s, got, sizeof got) : -1;
        CHECK(n == 1 && got[0] == 'b');
        CHECK(zuar_fs_symlink(root, "a/s", 3, "b", 1, 1) == ZUAR_E_EXISTS);
        CHECK(zuar_fs_symlink(root, "a/b", 3, "x", 1, 0) == ZUAR_E_EXISTS);
        CHECK(zuar_fs_symlink(root, "a/b/c.txt", 9, "x", 1, 0) ==
              ZUAR_E_EXISTS);
        if (s != NULL) {
            remove(s);
        }
        if (ro != NULL && ro_file != NULL && geteuid() != 0 &&
            zuar_fs_mkdirs(root, "ro", 2, 1) == ZUAR_OK &&
            chmod(ro, 0555) == 0) {
            CHECK(zuar_fs_mkdirs(ro, "d", 1, 1) == ZUAR_E_WRITE);
            CHECK(zuar_fs_create(ro_file, &f) == ZUAR_E_WRITE && f == NULL);
            CHECK(zuar_fs_symlink(ro, "l", 1, "x", 1, 0) == ZUAR_E_WRITE);
            chmod(ro, 0755);
        }
        if (ro != NULL) {
            remove(ro);
        }
        free(s);
        free(ro);
        free(ro_file);
    }
#endif
    remove(file);
    {
        char *b = zuar_path_join(root, "a/b", 3);
        char *a = zuar_path_join(root, "a", 1);
        if (b != NULL) {
            remove(b);
        }
        if (a != NULL) {
            remove(a);
        }
        free(a);
        free(b);
    }
    remove(root);
    free(root);
    free(file);
    free(nested);
}

/* Go's archive/tar TestParseNumber vectors (strconv.go's parseNumeric):
 * octal with spaces and NULs trimmed, base-256 two's complement. */
static void test_tar_numeric(void)
{
    static const struct {
        const char *in;
        size_t n;
        int ok;
        int64_t want;
    } cases[] = {
        {"", 0, 1, 0},
        {"0", 1, 1, 0},
        {"00000000227\0", 12, 1, 0227},
        {" 227 ", 5, 1, 0227},
        {"  1\0  ", 6, 1, 1},
        {"1 2", 3, 0, 0},
        {"8", 1, 0, 0},
        {"0x1", 3, 0, 0},
        {"-1", 2, 0, 0},
        {"777777777777777777777", 21, 1, INT64_C(0777777777777777777777)},
        /* 2^63: Go converts the uint64 to int64, wrapping; a size read so is
         * negative, which the reader refuses. */
        {"1000000000000000000000", 22, 1, INT64_MIN},
        {"2000000000000000000000", 22, 0, 0},
        {"\x80", 1, 1, 0},
        {"\x80\x00\x00\x05", 4, 1, 5},
        {"\x80\x7f\xff\xff\xff\xff\xff\xff\xff", 9, 1, INT64_MAX},
        {"\x80\x80\x00\x00\x00\x00\x00\x00\x00", 9, 0, 0},
        {"\xff", 1, 1, -1},
        {"\xff\xff\xff\xff\xff\xff\xff\xff\xff\xff\xff\xff", 12, 1, -1},
        {"\xff\x80\x00\x00\x00\x00\x00\x00\x00", 9, 1, INT64_MIN},
        {"\xff\x7f\xff\xff\xff\xff\xff\xff\xff", 9, 0, 0},
        {"\x80\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x01", 12, 1, 1},
        {"\x81\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00", 12, 0, 0},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        int64_t got = -7;
        int r = zuar_tar_numeric((const unsigned char *)cases[i].in,
                                 cases[i].n, &got);
        CHECK((r == 0) == cases[i].ok);
        if (cases[i].ok) {
            CHECK(got == cases[i].want);
        }
        if ((r == 0) != cases[i].ok || (cases[i].ok && got != cases[i].want)) {
            fprintf(stderr, "  numeric case %u\n", (unsigned)i);
        }
    }
}

/* Go's TestParsePAXTime vectors. */
static void test_tar_pax_time(void)
{
    static const struct {
        const char *in;
        int ok;
        double want;
    } cases[] = {
        {"1350244992.023960108", 1, 1350244992.023960108},
        {"1350244992.02396010", 1, 1350244992.0239601},
        {"1350244992.3", 1, 1350244992.3},
        {"1350244992", 1, 1350244992.0},
        {"-1.000000001", 1, -1.000000001},
        {"-1.0", 1, -1.0},
        {"-0.5", 1, -0.5},
        {"0", 1, 0.0},
        {"1.9999999999", 1, 1.999999999},
        {"-1.25", 1, -1.25},
        {"", 0, 0},
        {".5", 0, 0},
        {"1.", 1, 1.0},
        {"1..5", 0, 0},
        {"1e5", 0, 0},
        {"-", 0, 0},
        {"+1", 1, 1.0},
        {"1.-5", 0, 0},
        {"0x10", 0, 0},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        double got = -99;
        int r = zuar_tar_pax_time(cases[i].in, strlen(cases[i].in), &got);
        CHECK((r == 0) == cases[i].ok);
        if (cases[i].ok) {
            CHECK(fabs(got - cases[i].want) < 1e-6);
        }
        if ((r == 0) != cases[i].ok) {
            fprintf(stderr, "  pax time case %u: \"%s\"\n", (unsigned)i,
                    cases[i].in);
        }
    }
}

/* A header block whose checksum field holds `sum` in octal, then the
 * compressors' magic numbers as their formats state them. */
static void test_tar_checksum_magic(void)
{
    unsigned char b[512];
    unsigned long sum = 0;
    memset(b, 0, sizeof b);
    memcpy(b, "a.txt", 5);
    b[156] = '0';
    memset(b + 148, ' ', 8);
    for (size_t i = 0; i < sizeof b; i++) {
        sum += b[i];
    }
    sprintf((char *)b + 148, "%06lo", sum);
    b[155] = ' ';
    CHECK(zuar_tar_checksum_ok(b));
    b[149]++;
    CHECK(!zuar_tar_checksum_ok(b));
    b[149]--;
    /* A byte with the high bit set: the unsigned sum differs from the
     * signed one, and a header with either is accepted. */
    b[0] = 0xe9;
    CHECK(!zuar_tar_checksum_ok(b));
    sum += 0xe9 - 'a';
    sprintf((char *)b + 148, "%06lo", sum);
    b[155] = ' ';
    CHECK(zuar_tar_checksum_ok(b));
    sum -= 256;
    sprintf((char *)b + 148, "%06lo", sum);
    b[155] = ' ';
    CHECK(zuar_tar_checksum_ok(b));
    /* RFC 1952 2.3.1; bzip2's "BZh"; xz's 6-byte magic; RFC 8878 3.1.1;
     * the LZ4 frame format; compress(1)'s 0x1f9d. */
    static const unsigned char gz[] = {0x1f, 0x8b, 0x08};
    static const unsigned char bz[] = {'B', 'Z', 'h', '9'};
    static const unsigned char xz[] = {0xfd, '7', 'z', 'X', 'Z', 0x00};
    static const unsigned char zs[] = {0x28, 0xb5, 0x2f, 0xfd};
    static const unsigned char lz[] = {0x04, 0x22, 0x4d, 0x18};
    static const unsigned char z[] = {0x1f, 0x9d};
    CHECK(strcmp(zuar_tar_compressed(gz, sizeof gz), "gzip") == 0);
    CHECK(strcmp(zuar_tar_compressed(bz, sizeof bz), "bzip2") == 0);
    CHECK(strcmp(zuar_tar_compressed(xz, sizeof xz), "xz") == 0);
    CHECK(strcmp(zuar_tar_compressed(zs, sizeof zs), "zstd") == 0);
    CHECK(strcmp(zuar_tar_compressed(lz, sizeof lz), "lz4") == 0);
    CHECK(strcmp(zuar_tar_compressed(z, sizeof z), "compress") == 0);
    CHECK(zuar_tar_compressed(gz, 1) == NULL);
    CHECK(zuar_tar_compressed(xz, 5) == NULL);
    CHECK(zuar_tar_compressed(b, sizeof b) == NULL);
}

/* zuar_link_resolve(), row by row: the target resolved from the link's
 * directory, and every way out refused. */
static void test_link_resolve(void)
{
    static const struct {
        const char *member, *target;
        int windows;
        zuar_path_reason why;
        const char *rel, *resolved;
    } cases[] = {
        {"l", "a", 0, ZUAR_PATH_OK, "a", "a"},
        {"d/l", "f", 0, ZUAR_PATH_OK, "f", "d/f"},
        {"d/l", "../f", 0, ZUAR_PATH_OK, "../f", "f"},
        {"d/e/l", "../../f", 0, ZUAR_PATH_OK, "../../f", "f"},
        {"d/e/l", "../f", 0, ZUAR_PATH_OK, "../f", "d/f"},
        {"d/l", "./e//f/", 0, ZUAR_PATH_OK, "e/f", "d/e/f"},
        {"d/l", "../d", 0, ZUAR_PATH_OK, "../d", "d"},
        /* The link's own directory: "." in plain form, never "" (#52). */
        {"d/l", ".", 0, ZUAR_PATH_OK, ".", "d"},
        {"d/l", "./", 0, ZUAR_PATH_OK, ".", "d"},
        {"d/e/l", "././/", 0, ZUAR_PATH_OK, ".", "d/e"},
        {"l", "../f", 0, ZUAR_PATH_OUTSIDE, "", ""},
        {"d/l", "../../f", 0, ZUAR_PATH_OUTSIDE, "", ""},
        {"d/l", "..", 0, ZUAR_PATH_OUTSIDE, "", ""},
        {"l", ".", 0, ZUAR_PATH_OUTSIDE, "", ""},
        {"l", "./", 0, ZUAR_PATH_OUTSIDE, "", ""},
        {"d/l", "e/../f", 0, ZUAR_PATH_DOTDOT, "", ""},
        {"d/l", "e/..", 0, ZUAR_PATH_DOTDOT, "", ""},
        {"l", "", 0, ZUAR_PATH_EMPTY, "", ""},
        {"l", "/etc/passwd", 0, ZUAR_PATH_ABSOLUTE, "", ""},
        {"l", "C:/x", 0, ZUAR_PATH_COLON, "", ""},
        {"l", "a:b", 0, ZUAR_PATH_COLON, "", ""},
        {"l", "..\\x", 0, ZUAR_PATH_BACKSLASH, "", ""},
        {"l", "aux", 0, ZUAR_PATH_OK, "aux", "aux"},
        {"l", "aux", 1, ZUAR_PATH_RESERVED, "", ""},
        {"l", "x./y", 1, ZUAR_PATH_TRAILING, "", ""},
    };
    char rel[64], res[64];
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        size_t rl = 99, sl = 99;
        zuar_path_reason why = (zuar_path_reason)-1;
        zuar_status st = zuar_link_resolve(
            cases[i].member, strlen(cases[i].member), cases[i].target,
            strlen(cases[i].target), cases[i].windows, rel, &rl, res, &sl,
            &why);
        int ok = cases[i].why == ZUAR_PATH_OK;
        CHECK((st == ZUAR_OK) == ok);
        CHECK(why == cases[i].why);
        if (ok && st == ZUAR_OK) {
            CHECK(strcmp(rel, cases[i].rel) == 0 && rl == strlen(rel));
            CHECK(strcmp(res, cases[i].resolved) == 0 && sl == strlen(res));
        }
        if ((st == ZUAR_OK) != ok || why != cases[i].why) {
            fprintf(stderr, "  link case %u: %s -> %s\n", (unsigned)i,
                    cases[i].member, cases[i].target);
        }
    }
    {
        size_t rl, sl;
        zuar_path_reason why;
        CHECK(zuar_link_resolve("l", 1, "a\0b", 3, 0, rel, &rl, res, &sl,
                                &why) == ZUAR_E_PATH &&
              why == ZUAR_PATH_NUL);
    }
}

/* One ustar field as text: the octal number it holds. */
static uint64_t octal_field(const unsigned char *f, size_t n)
{
    uint64_t v = 0;
    for (size_t i = 0; i < n && f[i] >= '0' && f[i] <= '7'; i++) {
        v = v * 8 + (uint64_t)(f[i] - '0');
    }
    return v;
}

/* The writer's headers against POSIX's layout: plain ustar up to 100
 * ASCII bytes, a pax 'x' header with a "path" record past that or for
 * UTF-8, a "size" record from 8^11 bytes, and the mtime bounds. */
static void test_tarw_header(void)
{
    static unsigned char out[ZUAR_TARW_HEADER_MAX];
    char name[300];
    size_t len = 0;
    memset(name, 'a', sizeof name);

    CHECK(zuar_tarw_header(out, sizeof out, &len, name, 100, 5, 0) ==
          ZUAR_OK);
    CHECK(len == 512);
    CHECK(out[156] == '0');
    CHECK(memcmp(out + 257, USTAR, 6) == 0 && memcmp(out + 263, "00", 2) == 0);
    CHECK(octal_field(out + 124, 12) == 5);
    CHECK(zuar_tar_checksum_ok(out));
    CHECK(memcmp(out, name, 100) == 0);

    CHECK(zuar_tarw_header(out, sizeof out, &len, name, 101, 5, 0) ==
          ZUAR_OK);
    /* The pax header, its record padded to a block, the ustar header. */
    CHECK(len == 1536);
    CHECK(out[156] == 'x' && out[1024 + 156] == '0');
    CHECK(zuar_tar_checksum_ok(out) && zuar_tar_checksum_ok(out + 1024));
    CHECK(memcmp(out + 1024, name, 100) == 0);
    /* The record: "<len> path=<101 a>\n", 3 + 1 + 5 + 101 + 1 = 111. */
    CHECK(octal_field(out + 124, 12) == 111);
    CHECK(memcmp(out + 512, "111 path=", 9) == 0);
    CHECK(memcmp(out + 512 + 9, name, 101) == 0 && out[512 + 110] == '\n');

    /* Not ASCII: a pax path even when short. */
    CHECK(zuar_tarw_header(out, sizeof out, &len, "caf\xc3\xa9", 5, 1, 0) ==
          ZUAR_OK);
    CHECK(len == 1536 && out[156] == 'x');

    /* 8^11 - 1 bytes fit the 11 octal digits; 8^11 needs a size record. */
    CHECK(zuar_tarw_header(out, sizeof out, &len, "a", 1,
                           (UINT64_C(1) << 33) - 1, 0) == ZUAR_OK);
    CHECK(len == 512);
    CHECK(octal_field(out + 124, 12) == (UINT64_C(1) << 33) - 1);
    CHECK(zuar_tarw_header(out, sizeof out, &len, "a", 1,
                           UINT64_C(1) << 33, 0) == ZUAR_OK);
    CHECK(len == 1536 && out[156] == 'x');
    CHECK(memcmp(out + 512, "19 size=8589934592\n", 19) == 0);
    {
        /* The reader agrees: an archive of this header and nothing more
         * declares 8 GiB and is cut short. */
        int64_t sz = -1;
        CHECK(zuar_tar_numeric(out + 1024 + 124, 12, &sz) == 0 && sz == 0);
    }

    /* mtime: 0 and 8^11 - 1 written, past them refused; a fraction is
     * dropped. */
    CHECK(zuar_tarw_header(out, sizeof out, &len, "a", 1, 0, 0) == ZUAR_OK);
    CHECK(octal_field(out + 136, 12) == 0);
    CHECK(zuar_tarw_header(out, sizeof out, &len, "a", 1, 0,
                           ZUAR_TARW_MAX_TIME) == ZUAR_OK);
    CHECK(octal_field(out + 136, 12) == UINT64_C(8589934591));
    CHECK(zuar_tarw_header(out, sizeof out, &len, "a", 1, 0, 12.75) ==
          ZUAR_OK);
    CHECK(octal_field(out + 136, 12) == 12);
    CHECK(zuar_tarw_header(out, sizeof out, &len, "a", 1, 0, -1) ==
          ZUAR_E_UNWRITABLE);
    CHECK(zuar_tarw_header(out, sizeof out, &len, "a", 1, 0,
                           ZUAR_TARW_MAX_TIME + 1) == ZUAR_E_UNWRITABLE);
    /* Names: empty, a NUL, past ZUAR_TAR_NAME_MAX; and a short buffer. */
    CHECK(zuar_tarw_header(out, sizeof out, &len, "", 0, 0, 0) ==
          ZUAR_E_UNWRITABLE);
    CHECK(zuar_tarw_header(out, sizeof out, &len, "a\0b", 3, 0, 0) ==
          ZUAR_E_UNWRITABLE);
    {
        char *big = malloc(ZUAR_TAR_NAME_MAX + 1);
        CHECK(big != NULL);
        if (big != NULL) {
            memset(big, 'n', ZUAR_TAR_NAME_MAX + 1);
            CHECK(zuar_tarw_header(out, sizeof out, &len, big,
                                   ZUAR_TAR_NAME_MAX, 0, 0) == ZUAR_OK);
            CHECK(len <= ZUAR_TARW_HEADER_MAX);
            CHECK(zuar_tarw_header(out, sizeof out, &len, big,
                                   ZUAR_TAR_NAME_MAX + 1, 0, 0) ==
                  ZUAR_E_UNWRITABLE);
            free(big);
        }
    }
    CHECK(zuar_tarw_header(out, 511, &len, "a", 1, 0, 0) == ZUAR_E_ARG);
}

typedef struct {
    unsigned char buf[4096];
    size_t n;
} tar_collect;

static int tar_collect_sink(void *ctx, const unsigned char *b, size_t n)
{
    tar_collect *c = (tar_collect *)ctx;
    if (c->n + n > sizeof c->buf) {
        return 1;
    }
    memcpy(c->buf + c->n, b, n);
    c->n += n;
    return 0;
}

/* Written by the writer, read by the reader, from a path and from
 * memory: names, sizes, times and bytes come back. */
static void test_tar_round_trip(const char *dir)
{
    char *src = zuar_path_join(dir, "zuar-ctest-src.bin", 18);
    char *arc = zuar_path_join(dir, "zuar-ctest.tar", 14);
    char longname[200];
    unsigned char data[700];
    zuar_tarw *w = NULL;
    zuar_tar *t = NULL;
    zuar_limits lim;
    double v[ZUAR_N_LIMITS] = {1e6, 1073741824.0, 4294967296.0, 1000, 4096};
    FILE *f;

    CHECK(src != NULL && arc != NULL);
    if (src == NULL || arc == NULL) {
        free(src);
        free(arc);
        return;
    }
    for (size_t i = 0; i < sizeof data; i++) {
        data[i] = (unsigned char)(i * 7);
    }
    f = fopen(src, "wb");
    CHECK(f != NULL);
    if (f == NULL) {
        free(src);
        free(arc);
        return;
    }
    fwrite(data, 1, sizeof data, f);
    fclose(f);
    memset(longname, 'L', sizeof longname);
    CHECK(zuar_limits_set(&lim, v, ZUAR_N_LIMITS) == ZUAR_OK);

    CHECK(zuar_tarw_open(&w, arc, NULL, NULL) == ZUAR_OK);
    CHECK(zuar_tarw_add(w, "a.bin", 5, src, sizeof data, 1000) == ZUAR_OK);
    CHECK(zuar_tarw_add(w, longname, sizeof longname, src, sizeof data,
                        ZUAR_TARW_MAX_TIME) == ZUAR_OK);
    /* The source does not hold the size given: refused. */
    CHECK(zuar_tarw_add(w, "b", 1, src, sizeof data + 1, 0) == ZUAR_E_READ);
    CHECK(zuar_tarw_finish(w) == ZUAR_OK);
    zuar_tarw_close(w);

    /* Again without the refused member's leftovers. */
    CHECK(zuar_tarw_open(&w, arc, NULL, NULL) == ZUAR_OK);
    CHECK(zuar_tarw_add(w, "a.bin", 5, src, sizeof data, 1000) == ZUAR_OK);
    CHECK(zuar_tarw_add(w, longname, sizeof longname, src, sizeof data,
                        ZUAR_TARW_MAX_TIME) == ZUAR_OK);
    CHECK(zuar_tarw_finish(w) == ZUAR_OK);
    zuar_tarw_close(w);

    CHECK(zuar_tar_open(&t, NULL, 0, arc, &lim) == ZUAR_OK);
    if (t != NULL) {
        const zuar_tar_entry *e;
        size_t idx = 99;
        tar_collect c;
        uint64_t got = 0;
        CHECK(zuar_tar_count(t) == 2);
        e = zuar_tar_entry_at(t, 0);
        CHECK(e != NULL && e->name_len == 5 && memcmp(e->name, "a.bin", 5) == 0);
        CHECK(e != NULL && e->size == sizeof data && e->mtime == 1000);
        e = zuar_tar_entry_at(t, 1);
        CHECK(e != NULL && e->name_len == sizeof longname &&
              memcmp(e->name, longname, sizeof longname) == 0);
        CHECK(e != NULL && e->mtime == ZUAR_TARW_MAX_TIME);
        CHECK(zuar_tar_entry_at(t, 2) == NULL);
        CHECK(zuar_tar_find(t, longname, sizeof longname, &idx) == ZUAR_OK &&
              idx == 1);
        CHECK(zuar_tar_find(t, "zz", 2, &idx) == ZUAR_E_NO_MEMBER);
        CHECK(zuar_tar_check(t, 1) == ZUAR_OK);
        c.n = 0;
        CHECK(zuar_tar_stream(t, 1, 100, tar_collect_sink, &c, &got) == ZUAR_OK);
        CHECK(got == sizeof data && c.n == sizeof data &&
              memcmp(c.buf, data, sizeof data) == 0);
        /* A sink that refuses a piece (#37): the second of 300 bytes, then
         * the last, short one (700 = 300 + 300 + 100); what went before
         * is counted, the refused piece is not. */
        {
            collect s;
            memset(&s, 0, sizeof s);
            s.stop_at = 2;
            CHECK(zuar_tar_stream(t, 1, 300, collect_sink, &s, &got) == ZUAR_E_SINK);
            CHECK(got == 300 && s.n == 300 && s.calls == 2);
            memset(&s, 0, sizeof s);
            s.stop_at = 3;
            CHECK(zuar_tar_stream(t, 1, 300, collect_sink, &s, &got) == ZUAR_E_SINK);
            CHECK(got == 600 && s.n == 600 && s.calls == 3);
        }
        zuar_tar_close(t);
    }
    /* A max_member one byte short refuses the member before a byte. */
    v[1] = (double)sizeof data - 1;
    CHECK(zuar_limits_set(&lim, v, ZUAR_N_LIMITS) == ZUAR_OK);
    t = NULL;
    CHECK(zuar_tar_open(&t, NULL, 0, arc, &lim) == ZUAR_OK);
    if (t != NULL) {
        CHECK(zuar_tar_check(t, 0) == ZUAR_E_LIMIT_MEMBER);
        zuar_tar_close(t);
    }
    /* From memory: the same file's bytes. */
    {
        static unsigned char mem[8192];
        size_t n;
        f = fopen(arc, "rb");
        CHECK(f != NULL);
        if (f != NULL) {
            n = fread(mem, 1, sizeof mem, f);
            fclose(f);
            /* a.bin: header, 700 bytes in two blocks; the long name: pax
             * header, record, ustar header, two blocks; the end. */
            CHECK(n == 512 + 1024 + 1536 + 1024 + 1024);
            v[1] = 1073741824.0;
            CHECK(zuar_limits_set(&lim, v, ZUAR_N_LIMITS) == ZUAR_OK);
            t = NULL;
            CHECK(zuar_tar_open(&t, mem, n, NULL, &lim) == ZUAR_OK);
            CHECK(t != NULL && zuar_tar_count(t) == 2);
            zuar_tar_close(t);
            /* Cut inside the second member's data: malformed. */
            t = NULL;
            CHECK(zuar_tar_open(&t, mem, 512 + 1024 + 1536 + 600, NULL,
                                &lim) == ZUAR_E_MALFORMED);
            CHECK(t == NULL);
            /* The magic of a compressor zuarchive does not read first:
             * COMPRESSED, not MALFORMED; gzip's is decoded, and these
             * bytes are no gzip stream (Stage 6). */
            mem[0] = 'B';
            mem[1] = 'Z';
            mem[2] = 'h';
            CHECK(zuar_tar_open(&t, mem, n, NULL, &lim) == ZUAR_E_COMPRESSED);
            CHECK(zuar_tar_open(&t, mem, 10, NULL, &lim) == ZUAR_E_COMPRESSED);
            mem[0] = 0x1f;
            mem[1] = 0x8b;
            CHECK(zuar_tar_open(&t, mem, n, NULL, &lim) == ZUAR_E_MALFORMED);
            CHECK(zuar_tar_open(&t, mem, 10, NULL, &lim) == ZUAR_E_MALFORMED);
            CHECK(t == NULL);
        }
    }
    remove(src);
    remove(arc);
    free(src);
    free(arc);
}

/* ---- The codecs (zuar_codec.c, roadmap Stage 6) --------------------------
 * Oracles: the magic numbers as RFC 1952 2.3.1, RFC 8878 3.1.1 and the LZ4
 * frame format state them; the plain tar the compressed one was made from,
 * compressed here by zukomp's own encoders (a round trip: the R tests hold
 * the decoders to the system tools' output); CRC-32 computed bit by bit
 * from its definition. */

static uint32_t crc32_bits(const unsigned char *p, size_t n)
{
    uint32_t c = 0xffffffffu;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++) {
            c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1u)));
        }
    }
    return c ^ 0xffffffffu;
}

/* src[0..n) compressed by zukomp's encoder for codec into a new buffer. */
static unsigned char *encode(zu_codec codec, const unsigned char *src,
                             size_t n, size_t *out_n)
{
    const zukomp_api_v1 *api = zukomp_static_api();
    zu_encoder_opts o;
    size_t cap = 0, got = 0;
    unsigned char *dst;

    memset(&o, 0, sizeof o);
    o.struct_size = (uint32_t)sizeof o;
    o.codec = codec;
    o.level = ZU_LEVEL_DEFAULT;
    if (api->compress_bound(codec, ZU_LEVEL_DEFAULT, n, &cap) != ZU_OK) {
        return NULL;
    }
    dst = malloc(cap);
    if (dst == NULL) {
        return NULL;
    }
    if (api->compress_one(&o, src, n, dst, cap, &got) != ZU_OK) {
        free(dst);
        return NULL;
    }
    *out_n = got;
    return dst;
}

/* A tar of three members, written with the writer's header code: a.bin
 * (3000 bytes), b.txt (10) and c.bin (70000, past the decoder's 64 KiB
 * steps), then the end. *n is its size. */
static unsigned char *codec_tar(size_t *n, size_t sizes[3])
{
    static const char *names[3] = {"a.bin", "b.txt", "c.bin"};
    size_t cap = 3 * (512 + 70144) + 1024, len = 0;
    unsigned char *t = calloc(1, cap);
    uint32_t x = 12345;

    sizes[0] = 3000;
    sizes[1] = 10;
    sizes[2] = 70000;
    if (t == NULL) {
        return NULL;
    }
    for (int m = 0; m < 3; m++) {
        size_t h = 0;
        if (zuar_tarw_header(t + len, cap - len, &h, names[m], 5, sizes[m],
                             1000) != ZUAR_OK) {
            free(t);
            return NULL;
        }
        len += h;
        for (size_t i = 0; i < sizes[m]; i++) {
            /* Text-like for a.bin, a pseudo-random byte stream for c.bin. */
            x = x * 1103515245u + 12345u;
            t[len + i] = m == 2 ? (unsigned char)(x >> 16)
                                : (unsigned char)('a' + (i % 26));
        }
        len += (sizes[m] + 511) / 512 * 512;
    }
    *n = len + 1024;
    return t;
}

typedef struct {
    unsigned char *buf;
    size_t n, cap;
} grow_sink;

static int grow_put(void *ctx, const unsigned char *b, size_t n)
{
    grow_sink *g = ctx;
    if (g->n + n > g->cap) {
        size_t cap = (g->n + n) * 2;
        unsigned char *p = realloc(g->buf, cap);
        if (p == NULL) {
            return 1;
        }
        g->buf = p;
        g->cap = cap;
    }
    memcpy(g->buf + g->n, b, n);
    g->n += n;
    return 0;
}

/* Every member of t read (in reverse order, so the decoder goes back
 * between them) equals the plain tar's bytes at its data offset. */
static void check_members(zuar_tar *t, const unsigned char *plain)
{
    size_t n = zuar_tar_count(t);
    CHECK(n == 3);
    for (size_t k = n; k-- > 0;) {
        const zuar_tar_entry *e = zuar_tar_entry_at(t, k);
        grow_sink g = {NULL, 0, 0};
        uint64_t got = 0;
        CHECK(zuar_tar_stream(t, k, 1000, grow_put, &g, &got) == ZUAR_OK);
        CHECK(e != NULL && got == e->size && g.n == e->size);
        CHECK(e != NULL && g.n == e->size &&
              (g.n == 0 || memcmp(g.buf, plain + e->data_ofs, g.n) == 0));
        free(g.buf);
    }
}

static zuar_status read_mem(void *ctx, uint64_t ofs, unsigned char *dst,
                            size_t n)
{
    memcpy(dst, (const unsigned char *)ctx + ofs, n);
    return ZUAR_OK;
}

static void test_codecs(const char *dir)
{
    static const unsigned char gz[] = {0x1f, 0x8b, 0x08};
    static const unsigned char zs[] = {0x28, 0xb5, 0x2f, 0xfd};
    static const unsigned char l4[] = {0x04, 0x22, 0x4d, 0x18};
    static const zu_codec codecs[3] = {ZU_CODEC_GZIP, ZU_CODEC_ZSTD,
                                       ZU_CODEC_LZ4_FRAME};
    static const zuar_outer outers[3] = {ZUAR_OUTER_GZIP, ZUAR_OUTER_ZSTD,
                                         ZUAR_OUTER_LZ4};
    double v[ZUAR_N_LIMITS] = {1e6, 1073741824.0, 4294967296.0, 1000, 4096};
    zuar_limits lim;
    size_t plain_n = 0, sizes[3];
    unsigned char *plain = codec_tar(&plain_n, sizes);
    char *path = zuar_path_join(dir, "zuar-ctest.tar.x", 16);

    CHECK(zuar_outer_detect(gz, 2) == ZUAR_OUTER_GZIP);
    CHECK(zuar_outer_detect(gz, 1) == ZUAR_OUTER_NONE);
    CHECK(zuar_outer_detect(zs, 4) == ZUAR_OUTER_ZSTD);
    CHECK(zuar_outer_detect(zs, 3) == ZUAR_OUTER_NONE);
    CHECK(zuar_outer_detect(l4, 4) == ZUAR_OUTER_LZ4);
    CHECK(zuar_outer_detect(l4, 3) == ZUAR_OUTER_NONE);
    CHECK(zuar_outer_detect(NULL, 4) == ZUAR_OUTER_NONE);
    CHECK(zuar_outer_detect(ZIP_LOCAL, 4) == ZUAR_OUTER_NONE);
    CHECK(strcmp(zuar_outer_name(ZUAR_OUTER_GZIP), "gzip") == 0);
    CHECK(strcmp(zuar_outer_name(ZUAR_OUTER_ZSTD), "zstd") == 0);
    CHECK(strcmp(zuar_outer_name(ZUAR_OUTER_LZ4), "lz4") == 0);
    CHECK(zuar_outer_name(ZUAR_OUTER_NONE) == NULL);

    CHECK(plain != NULL && path != NULL);
    CHECK(zuar_limits_set(&lim, v, ZUAR_N_LIMITS) == ZUAR_OK);
    if (plain == NULL || path == NULL) {
        free(plain);
        free(path);
        return;
    }
    for (int c = 0; c < 3; c++) {
        size_t cn = 0, an = 0, bn = 0, cut = 4 * 512;
        unsigned char *cz = encode(codecs[c], plain, plain_n, &cn);
        unsigned char *a = encode(codecs[c], plain, cut, &an);
        unsigned char *b = encode(codecs[c], plain + cut, plain_n - cut, &bn);
        unsigned char *two = NULL, *more = NULL;
        zuar_tar *t = NULL;
        zuar_format f = ZUAR_FORMAT_NONE;
        FILE *fp;

        CHECK(cz != NULL && a != NULL && b != NULL);
        if (cz == NULL || a == NULL || b == NULL) {
            free(cz);
            free(a);
            free(b);
            continue;
        }
        CHECK(zuar_outer_detect(cz, cn) == outers[c]);

        /* From memory and from a path: the plain tar's members. */
        CHECK(zuar_tar_open(&t, cz, cn, NULL, &lim) == ZUAR_OK);
        if (t != NULL) {
            check_members(t, plain);
            zuar_tar_close(t);
            t = NULL;
        }
        fp = fopen(path, "wb");
        CHECK(fp != NULL);
        if (fp != NULL) {
            fwrite(cz, 1, cn, fp);
            fclose(fp);
            CHECK(zuar_tar_open(&t, NULL, 0, path, &lim) == ZUAR_OK);
            if (t != NULL) {
                check_members(t, plain);
                zuar_tar_close(t);
                t = NULL;
            }
            CHECK(zuar_detect_input(NULL, 0, path, &f) == ZUAR_OK &&
                  f == ZUAR_FORMAT_TAR);
        }
        CHECK(zuar_detect_input(cz, cn, NULL, &f) == ZUAR_OK &&
              f == ZUAR_FORMAT_TAR);
        /* Not a tar inside: no format. */
        {
            size_t zn = 0;
            unsigned char *zz = encode(codecs[c], ZIP_LOCAL, 4, &zn);
            CHECK(zz != NULL && zuar_detect_input(zz, zn, NULL, &f) ==
                                    ZUAR_OK && f == ZUAR_FORMAT_NONE);
            free(zz);
        }

        /* Two members or frames, one after the other: one stream. */
        two = malloc(an + bn);
        more = malloc(cn + 1);
        CHECK(two != NULL && more != NULL);
        if (two != NULL && more != NULL) {
            memcpy(two, a, an);
            memcpy(two + an, b, bn);
            CHECK(zuar_tar_open(&t, two, an + bn, NULL, &lim) == ZUAR_OK);
            if (t != NULL) {
                check_members(t, plain);
                zuar_tar_close(t);
                t = NULL;
            }
            /* A byte after the stream, and the stream cut at every
             * length: refused, never read. */
            memcpy(more, cz, cn);
            more[cn] = 0;
            CHECK(zuar_tar_open(&t, more, cn + 1, NULL, &lim) ==
                  ZUAR_E_MALFORMED);
            for (size_t k = 1; k < cn; k += (k < 64 || k > cn - 64) ? 1 : 97) {
                zuar_status st = zuar_tar_open(&t, cz, k, NULL, &lim);
                CHECK(st == ZUAR_E_MALFORMED);
                CHECK(t == NULL);
                if (st == ZUAR_OK) {
                    zuar_tar_close(t);
                    t = NULL;
                }
            }
        }

        /* max_total counts the decoded bytes, max_ratio those over the
         * compressed ones: one byte under, at and over each. */
        {
            zuar_limits l2 = lim;
            l2.max_total = (double)plain_n - 1;
            CHECK(zuar_tar_open(&t, cz, cn, NULL, &l2) == ZUAR_E_LIMIT_TOTAL);
            l2.max_total = (double)plain_n;
            CHECK(zuar_tar_open(&t, cz, cn, NULL, &l2) == ZUAR_OK);
            zuar_tar_close(t);
            t = NULL;
            l2 = lim;
            l2.max_ratio = ((double)plain_n - 1) / (double)cn;
            CHECK(zuar_tar_open(&t, cz, cn, NULL, &l2) == ZUAR_E_LIMIT_RATIO);
            l2.max_ratio = (double)plain_n / (double)cn;
            CHECK(zuar_tar_open(&t, cz, cn, NULL, &l2) == ZUAR_OK);
            zuar_tar_close(t);
            t = NULL;
        }

        /* The stream itself: tell, skip, rewind, and a sticky failure. */
        {
            static const zuar_dstream_bounds none = {0, ZUAR_OK, 0};
            zuar_dstream_bounds capped = {100, ZUAR_E_LIMIT_TOTAL, 0};
            zuar_dstream *d = NULL;
            unsigned char buf[600];
            size_t got = 0;
            CHECK(zuar_dstream_new(&d, 0, read_mem, cz, 0, cn, &none) ==
                  ZUAR_E_ARG && d == NULL);
            CHECK(zuar_dstream_new(&d, (int)outers[c], NULL, cz, 0, cn,
                                   &none) == ZUAR_E_ARG);
            CHECK(zuar_dstream_new(&d, (int)outers[c], read_mem, cz, 0, cn,
                                   &none) == ZUAR_OK);
            if (d != NULL) {
                CHECK(zuar_dstream_skip(d, 512) == ZUAR_OK);
                CHECK(zuar_dstream_tell(d) == 512);
                CHECK(zuar_dstream_read(d, buf, sizeof buf, &got) == ZUAR_OK &&
                      got == sizeof buf &&
                      memcmp(buf, plain + 512, sizeof buf) == 0);
                CHECK(zuar_dstream_rewind(d) == ZUAR_OK);
                CHECK(zuar_dstream_tell(d) == 0);
                CHECK(zuar_dstream_read(d, buf, 10, &got) == ZUAR_OK &&
                      got == 10 && memcmp(buf, plain, 10) == 0);
                /* Past the end: a short read, then a short skip. */
                CHECK(zuar_dstream_skip(d, plain_n - 10) == ZUAR_OK);
                CHECK(zuar_dstream_read(d, buf, 1, &got) == ZUAR_OK &&
                      got == 0);
                CHECK(zuar_dstream_rewind(d) == ZUAR_OK);
                CHECK(zuar_dstream_skip(d, plain_n + 1) == ZUAR_E_MALFORMED);
                zuar_dstream_free(d);
                d = NULL;
            }
            CHECK(zuar_dstream_new(&d, (int)outers[c], read_mem, cz, 0, cn,
                                   &capped) == ZUAR_OK);
            if (d != NULL) {
                CHECK(zuar_dstream_read(d, buf, 100, &got) == ZUAR_OK &&
                      got == 100);
                CHECK(zuar_dstream_read(d, buf, 1, &got) == ZUAR_E_LIMIT_TOTAL);
                CHECK(zuar_dstream_read(d, buf, 1, &got) == ZUAR_E_LIMIT_TOTAL);
                CHECK(zuar_dstream_rewind(d) == ZUAR_OK);
                CHECK(zuar_dstream_read(d, buf, 100, &got) == ZUAR_OK &&
                      got == 100);
                zuar_dstream_free(d);
            }
            zuar_dstream_free(NULL);
        }
        free(two);
        free(more);
        free(cz);
        free(a);
        free(b);
    }
    remove(path);
    free(path);
    free(plain);
}

/* A ZIP of one member, method 93, its payload a zstd frame of data, the
 * declared size given (APPNOTE.TXT 4.3.7, 4.3.12, 4.3.16). */
static size_t zip93(unsigned char *out, const unsigned char *payload,
                    size_t pn, uint32_t crc, uint32_t size)
{
    size_t at = 0, cd;
    put32(out, 0x04034b50ul);
    put16(out + 4, 20);
    put16(out + 6, 0);
    put16(out + 8, 93);
    put16(out + 10, 0);
    put16(out + 12, 0x21);
    put32(out + 14, crc);
    put32(out + 18, (unsigned long)pn);
    put32(out + 22, size);
    put16(out + 26, 1);
    put16(out + 28, 0);
    out[30] = 'z';
    memcpy(out + 31, payload, pn);
    at = 31 + pn;
    cd = at;
    put32(out + at, 0x02014b50ul);
    put16(out + at + 4, 20);
    put16(out + at + 6, 20);
    put16(out + at + 8, 0);
    put16(out + at + 10, 93);
    put16(out + at + 12, 0);
    put16(out + at + 14, 0x21);
    put32(out + at + 16, crc);
    put32(out + at + 20, (unsigned long)pn);
    put32(out + at + 24, size);
    put16(out + at + 28, 1);
    memset(out + at + 30, 0, 12);
    put32(out + at + 42, 0);
    out[at + 46] = 'z';
    at += 47;
    put32(out + at, 0x06054b50ul);
    put16(out + at + 4, 0);
    put16(out + at + 6, 0);
    put16(out + at + 8, 1);
    put16(out + at + 10, 1);
    put32(out + at + 12, (unsigned long)(at - cd));
    put32(out + at + 16, (unsigned long)cd);
    put16(out + at + 20, 0);
    return at + 22;
}

static void test_zip_zstd(void)
{
    double v[ZUAR_N_LIMITS] = {1e6, 1073741824.0, 4294967296.0, 1000, 4096};
    unsigned char data[5000];
    zuar_limits lim;
    size_t fn = 0;
    unsigned char *frame;
    unsigned char *zip;
    uint32_t crc;

    for (size_t i = 0; i < sizeof data; i++) {
        data[i] = (unsigned char)("zstd member "[i % 12]);
    }
    crc = crc32_bits(data, sizeof data);
    CHECK(crc32_bits((const unsigned char *)"hello", 5) == 0x3610a686u);
    CHECK(zuar_limits_set(&lim, v, ZUAR_N_LIMITS) == ZUAR_OK);
    frame = encode(ZU_CODEC_ZSTD, data, sizeof data, &fn);
    zip = malloc(fn + 200);
    CHECK(frame != NULL && zip != NULL);
    if (frame != NULL && zip != NULL) {
        /* The declared size, one under it and one over it. */
        for (int k = -1; k <= 1; k++) {
            size_t n = zip93(zip, frame, fn, crc, (uint32_t)(sizeof data + k));
            zuar_zip *z = NULL;
            CHECK(zuar_zip_open(&z, zip, n, NULL, &lim) == ZUAR_OK);
            if (z != NULL) {
                grow_sink g = {NULL, 0, 0};
                uint64_t got = 0;
                zuar_status st = zuar_zip_stream(z, 0, 64, grow_put, &g, &got);
                if (k == 0) {
                    CHECK(st == ZUAR_OK && got == sizeof data &&
                          memcmp(g.buf, data, sizeof data) == 0);
                } else {
                    CHECK(st == ZUAR_E_MALFORMED);
                    CHECK(got <= sizeof data + k);
                }
                free(g.buf);
                zuar_zip_close(z);
            }
        }
        /* A wrong CRC-32: every byte handed over, then CRC. */
        {
            size_t n = zip93(zip, frame, fn, crc ^ 1u, (uint32_t)sizeof data);
            zuar_zip *z = NULL;
            CHECK(zuar_zip_open(&z, zip, n, NULL, &lim) == ZUAR_OK);
            if (z != NULL) {
                grow_sink g = {NULL, 0, 0};
                uint64_t got = 0;
                CHECK(zuar_zip_stream(z, 0, 0, grow_put, &g, &got) == ZUAR_E_CRC);
                CHECK(got == sizeof data);
                free(g.buf);
                zuar_zip_close(z);
            }
        }
        /* The frame cut short: MALFORMED. */
        {
            size_t n = zip93(zip, frame, fn - 1, crc, (uint32_t)sizeof data);
            zuar_zip *z = NULL;
            CHECK(zuar_zip_open(&z, zip, n, NULL, &lim) == ZUAR_OK);
            if (z != NULL) {
                grow_sink g = {NULL, 0, 0};
                uint64_t got = 0;
                CHECK(zuar_zip_stream(z, 0, 0, grow_put, &g, &got) ==
                      ZUAR_E_MALFORMED);
                free(g.buf);
                zuar_zip_close(z);
            }
        }
    }
    free(frame);
    free(zip);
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
    test_path_clean();
    test_zipw_rules();
    test_zip_write(dir);
    test_fs(dir);
    test_cfb_read(dir);
    test_cfb_helpers();
    test_tar_numeric();
    test_tar_pax_time();
    test_tar_checksum_magic();
    test_link_resolve();
    test_tarw_header();
    test_tar_round_trip(dir);
    test_codecs(dir);
    test_zip_zstd();
    printf("zuar_ctest: %d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
