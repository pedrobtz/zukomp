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

int main(void)
{
    const char *dir = getenv("TMPDIR");
    if (dir == NULL || dir[0] == '\0') {
        dir = "/tmp";
    }
    test_detect();
    test_limits();
    test_handle(dir);
    printf("zuar_ctest: %d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
