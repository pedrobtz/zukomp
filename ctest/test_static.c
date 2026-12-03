/* zukomp_static_api(), from the archive's own objects (#173).
 *
 * zkt_static links the objects of src/archive/ -- the compilation that becomes
 * libzukomp.a: ZU_INT_ARCHIVE, a const registry, renamed vendored symbols --
 * and nothing else. It includes zukomp.h alone, as a consumer does. So
 * `make -C ctest static-asan` puts the archive's code paths, not only the
 * shared object's, under ASan and UBSan with no R in the process.
 *
 * The oracle is the input (round trips), the limits zukomp.h documents
 * (straddled at limit - 1, limit, limit + 1), the codec list the archive
 * promises, and four threads decoding through a table nobody initialised. */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "zukomp.h"

static long checks = 0, failures = 0;

#define CHECK(cond)                                                        \
    do {                                                                   \
        checks++;                                                          \
        if (!(cond)) {                                                     \
            failures++;                                                    \
            fprintf(stderr, "%s:%d: FAILED %s\n", __FILE__, __LINE__,      \
                    #cond);                                                \
        }                                                                  \
    } while (0)

static const char *const names[] = {
    "identity", "deflate-raw", "zlib", "gzip", "zstd", "lz4-frame",
    "lz4-block", "snappy-frame", "snappy-raw"
};
#define N_CODECS (sizeof(names) / sizeof(names[0]))

static void payload(uint8_t *p, size_t n, int kind)
{
    static const char words[] = "zukomp's codecs in libzukomp.a, any thread. ";
    uint64_t x = 20261202u;
    for (size_t i = 0; i < n; i++) {
        if (kind == 0) {
            p[i] = (uint8_t) words[(i * 7 / 5) % (sizeof(words) - 1)];
        } else {
            x = (16807u * x) % 2147483647u;
            p[i] = (uint8_t) (x >> 7);
        }
    }
}

static zu_status encode(const zukomp_api_v1 *api, zu_codec c, int32_t level,
                        const uint8_t *src, size_t n, uint8_t **out,
                        size_t *out_n)
{
    size_t cap = 0;
    zu_status st = api->compress_bound(c, level, n, &cap);
    if (st != ZU_OK) {
        return st;
    }
    *out = malloc(cap ? cap : 1);
    if (*out == NULL) {
        return ZU_ERR_MEMORY;
    }
    zu_encoder_opts o;
    memset(&o, 0, sizeof(o));
    o.struct_size = (uint32_t) sizeof(o);
    o.codec = c;
    o.level = level;
    return api->compress_one(&o, src, n, *out, cap, out_n);
}

static zu_status decode_one(const zukomp_api_v1 *api, zu_codec c,
                            const uint8_t *src, size_t n, uint8_t *dst,
                            size_t cap, uint64_t max_output, size_t *got)
{
    zu_decoder_opts o;
    memset(&o, 0, sizeof(o));
    o.struct_size = (uint32_t) sizeof(o);
    o.codec = c;
    o.max_output = max_output;
    o.flags = ZU_DEC_REJECT_TRAILING;
    return api->decompress_one(&o, src, n, dst, cap, got);
}

/* Streaming, `in` input and `out` output bytes per call. */
static zu_status decode_stream(const zukomp_api_v1 *api, zu_codec c,
                               const uint8_t *src, size_t n, uint8_t *dst,
                               size_t cap, size_t in, size_t out, size_t *got)
{
    zu_decoder_opts o;
    memset(&o, 0, sizeof(o));
    o.struct_size = (uint32_t) sizeof(o);
    o.codec = c;
    zu_decoder *d = NULL;
    zu_status st = api->decoder_new(&d, &o);
    if (st != ZU_OK) {
        return st;
    }
    zu_buffer b;
    memset(&b, 0, sizeof(b));
    b.src = src;
    b.dst = dst;
    for (int guard = 0; guard < 10000000; guard++) {
        size_t s0 = b.src_pos, d0 = b.dst_pos;
        b.src_size = (n - s0 > in) ? s0 + in : n;
        b.dst_size = (cap - d0 > out) ? d0 + out : cap;
        st = api->decoder_process(d, &b, b.src_size == n ? ZU_FINISH : ZU_RUN);
        if (st == ZU_STREAM_END || (int) st >= (int) ZU_ERR_INVALID_ARGUMENT) {
            break;
        }
        if (b.src_pos == s0 && b.dst_pos == d0 && b.src_size == n &&
            b.dst_size == cap) {
            break;
        }
    }
    *got = b.dst_pos;
    api->decoder_free(d);
    return st;
}

static void test_table(const zukomp_api_v1 *api)
{
    CHECK(api == zukomp_static_api());          /* one table, stable */
    CHECK(api->abi_version == (uint32_t) ZUKOMP_ABI_VERSION);
    CHECK(api->struct_size == (uint32_t) sizeof(zukomp_api_v1));
    CHECK(api->abi() == (uint32_t) ZUKOMP_ABI_VERSION);

    size_t n = 0;
    CHECK(api->codec_list(NULL, 0, &n) == ZU_OK && n == N_CODECS);
    for (size_t i = 0; i < N_CODECS; i++) {
        zu_codec c = api->codec_lookup(names[i]);
        CHECK(c != ZU_CODEC_NONE && api->codec_available(c));
        zu_codec_info info;
        memset(&info, 0, sizeof(info));
        info.struct_size = (uint32_t) sizeof(info);
        CHECK(api->codec_get_info(c, &info) == ZU_OK &&
              strcmp(info.name, names[i]) == 0);
    }
    CHECK(!api->codec_available(api->codec_lookup("brotli")));

    /* Complete and immutable (#146): a vtable the shared object's registry
       would take is refused, and nothing changes. */
    zu_codec_vtable v;
    memset(&v, 0, sizeof(v));
    v.struct_size = (uint32_t) sizeof(v);
    v.codec = (uint32_t) ZU_CODEC_VENDOR_BASE + 3u;
    v.name = "ctest-probe";
    v.source = "ctest";
    CHECK(api->register_codec(&v) == ZU_ERR_UNSUPPORTED);
    CHECK(api->register_codec(NULL) == ZU_ERR_UNSUPPORTED);
    CHECK(api->codec_list(NULL, 0, &n) == ZU_OK && n == N_CODECS);
    CHECK(api->codec_lookup("ctest-probe") == ZU_CODEC_NONE);
}

static void test_roundtrips(const zukomp_api_v1 *api)
{
    static const size_t sizes[] = { 0, 1, 1000, 70000 };
    static const size_t chunks[][2] = { { 1u << 20, 1u << 20 }, { 1, 1 },
                                        { 7, 3 }, { 4096, 65536 } };
    for (size_t i = 0; i < N_CODECS; i++) {
        zu_codec c = api->codec_lookup(names[i]);
        zu_codec_info info;
        memset(&info, 0, sizeof(info));
        info.struct_size = (uint32_t) sizeof(info);
        CHECK(api->codec_get_info(c, &info) == ZU_OK);
        const int32_t levels[] = { ZU_LEVEL_DEFAULT, info.level_fast,
                                   info.level_best };
        for (size_t s = 0; s < sizeof(sizes) / sizeof(sizes[0]); s++) {
            for (int kind = 0; kind < 2; kind++) {
                const size_t n = sizes[s];
                uint8_t *src = malloc(n + 1), *dst = malloc(n + 1);
                payload(src, n, kind);
                for (size_t l = 0; l < 3; l++) {
                    /* The slow ends of zstd and lz4-hc on the small sizes
                       only: this runs under ASan too. */
                    if (l == 2 && n > 1000) {
                        continue;
                    }
                    uint8_t *enc = NULL;
                    size_t en = 0, got = 0;
                    CHECK(encode(api, c, levels[l], src, n, &enc, &en) == ZU_OK);
                    CHECK(decode_one(api, c, enc, en, dst, n, n, &got) == ZU_OK &&
                          got == n && (n == 0 || memcmp(dst, src, n) == 0));
                    /* Limits bind through this table as through the other:
                       max_output at n - 1 refuses, n and n + 1 decode.
                       (n > 1: a max_output of 0 means no limit.) */
                    if (n > 1) {
                        CHECK(decode_one(api, c, enc, en, dst, n + 1, n - 1,
                                         &got) == ZU_ERR_OUTPUT_LIMIT);
                        CHECK(decode_one(api, c, enc, en, dst, n + 1, n + 1,
                                         &got) == ZU_OK && got == n);
                    }
                    if (l == 0) {
                        for (size_t k = 0; k < 4; k++) {
                            if (n > 1000 && chunks[k][0] < 7) {
                                continue;
                            }
                            got = 0;
                            zu_status st = decode_stream(api, c, enc, en, dst, n,
                                                         chunks[k][0],
                                                         chunks[k][1], &got);
                            CHECK(st == ZU_STREAM_END && got == n &&
                                  (n == 0 || memcmp(dst, src, n) == 0));
                            if (st != ZU_STREAM_END) {
                                fprintf(stderr, "  %s n %zu chunk %zu/%zu: %s\n",
                                        names[i], n, chunks[k][0], chunks[k][1],
                                        api->status_string(st));
                            }
                        }
                    }
                    free(enc);
                }
                free(src);
                free(dst);
            }
        }
    }
}

static void test_sniff(const zukomp_api_v1 *api)
{
    uint8_t src[600];
    payload(src, sizeof(src), 0);
    static const char *const framed[] = { "gzip", "zlib", "zstd", "lz4-frame",
                                          "snappy-frame" };
    for (size_t i = 0; i < 5; i++) {
        zu_codec c = api->codec_lookup(framed[i]), got = ZU_CODEC_NONE;
        uint8_t *enc = NULL;
        size_t en = 0;
        CHECK(encode(api, c, ZU_LEVEL_DEFAULT, src, sizeof(src), &enc, &en) == ZU_OK);
        CHECK(api->sniff(enc, en, &got) == ZU_OK && got == c);
        free(enc);
    }
}

/* Four threads, the first calls into the table racing each other: the
   archive needs no initialisation, so there is nothing to race on. */
static void *thread_body(void *arg)
{
    long *bad = arg;
    const zukomp_api_v1 *api = zukomp_static_api();
    uint8_t src[5000], dst[5000];
    payload(src, sizeof(src), 0);
    for (size_t i = 0; i < N_CODECS; i++) {
        zu_codec c = api->codec_lookup(names[i]);
        uint8_t *enc = NULL;
        size_t en = 0, got = 0;
        if (encode(api, c, ZU_LEVEL_DEFAULT, src, sizeof(src), &enc, &en) != ZU_OK ||
            decode_one(api, c, enc, en, dst, sizeof(dst), sizeof(dst), &got) != ZU_OK ||
            got != sizeof(src) || memcmp(dst, src, got) != 0) {
            (*bad)++;
        }
        free(enc);
    }
    return NULL;
}

static void test_threads(void)
{
    pthread_t t[4];
    long bad[4] = { 0, 0, 0, 0 };
    for (int i = 0; i < 4; i++) {
        CHECK(pthread_create(&t[i], NULL, thread_body, &bad[i]) == 0);
    }
    for (int i = 0; i < 4; i++) {
        pthread_join(t[i], NULL);
        CHECK(bad[i] == 0);
    }
}

int main(void)
{
    test_threads();
    const zukomp_api_v1 *api = zukomp_static_api();
    CHECK(api != NULL);
    if (api == NULL) {
        return 1;
    }
    test_table(api);
    test_roundtrips(api);
    test_sniff(api);
    printf("zkt_static: %ld checks, %ld failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
