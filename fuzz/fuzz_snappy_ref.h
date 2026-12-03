/* Reference decoders for snappy-raw and snappy-frame (#173), for
 * fuzz_oracle.h.
 *
 * Snappy has no C reference library to link, so these are written here, from
 * Google's format_description.txt and framing_format.txt alone, sharing no
 * code with carquet's decoder or src/codec_snappy.c: a byte-at-a-time
 * interpreter of the tag stream, and a chunk walker with a bitwise CRC-32C.
 * Slow and plain on purpose. They decide what the format defines; zukomp's
 * decoder must agree with them on the verdict and on every byte.
 *
 * Two of zukomp's documented ceilings are applied here as well, since the
 * comparison is of verdicts and the format leaves them open: the 16 MiB fuzz
 * cap (OUTPUT_LIMIT), and a compressed chunk body larger than the most any
 * encoder needs for 64 KiB (32 + 65536 + 65536 / 6 = 76490 bytes), which
 * zukomp refuses as UNSUPPORTED rather than buffer. Both refuse there. */
#ifndef ZU_FUZZ_SNAPPY_REF_H
#define ZU_FUZZ_SNAPPY_REF_H

/* One raw block, `n` bytes, decoded into `out` (room for `room` bytes).
   Returns 1 and the length on a valid block, 0 otherwise. A block whose
   declared length exceeds `room` is reported as *too_big. */
static int zu_fuzz_snappy_block(const uint8_t *p, size_t n, uint8_t *out,
                                size_t room, size_t *len, int *too_big)
{
    *too_big = 0;
    uint64_t want = 0;
    size_t i = 0;
    for (int shift = 0;; shift += 7) {
        if (i == n || shift > 28) {
            return 0;
        }
        uint8_t b = p[i++];
        want |= (uint64_t) (b & 0x7f) << shift;
        if (!(b & 0x80)) {
            break;
        }
    }
    if (want > 0xffffffffu) {
        return 0;
    }
    if (want > room) {
        *too_big = 1;
        return 0;
    }
    size_t o = 0;
    while (i < n) {
        uint8_t tag = p[i++];
        size_t length, offset;
        switch (tag & 3) {
        case 0: {
            length = (size_t) (tag >> 2) + 1;
            if (length > 60) {
                size_t extra = length - 60;          /* 1..4 bytes */
                if (n - i < extra) {
                    return 0;
                }
                length = 0;
                for (size_t k = 0; k < extra; k++) {
                    length |= (size_t) p[i + k] << (8 * k);
                }
                length += 1;
                i += extra;
            }
            if (n - i < length || want - o < length) {
                return 0;
            }
            memcpy(out + o, p + i, length);
            o += length;
            i += length;
            continue;
        }
        case 1:
            if (n - i < 1) {
                return 0;
            }
            length = 4 + ((tag >> 2) & 7);
            offset = ((size_t) (tag >> 5) << 8) | p[i];
            i += 1;
            break;
        case 2:
            if (n - i < 2) {
                return 0;
            }
            length = (size_t) (tag >> 2) + 1;
            offset = (size_t) p[i] | ((size_t) p[i + 1] << 8);
            i += 2;
            break;
        default:
            if (n - i < 4) {
                return 0;
            }
            length = (size_t) (tag >> 2) + 1;
            offset = (size_t) p[i] | ((size_t) p[i + 1] << 8) |
                     ((size_t) p[i + 2] << 16) | ((size_t) p[i + 3] << 24);
            i += 4;
            break;
        }
        if (offset == 0 || offset > o || want - o < length) {
            return 0;
        }
        for (size_t k = 0; k < length; k++, o++) {
            out[o] = out[o - offset];           /* byte by byte: overlaps */
        }
    }
    if (o != want) {
        return 0;
    }
    *len = o;
    return 1;
}

static void zu_fuzz_ref_snappy_raw(const uint8_t *data, size_t size,
                                   zu_fuzz_run *r)
{
    memset(r, 0, sizeof(*r));
    r->st = ZU_ERR_INVALID_DATA;
    zu_fuzz_reserve(r, ZU_FUZZ_MAX_OUTPUT);
    size_t len = 0;
    int too_big = 0;
    if (zu_fuzz_snappy_block(data, size, r->out, ZU_FUZZ_MAX_OUTPUT, &len,
                             &too_big)) {
        r->len = len;
        r->st = ZU_OK;
    } else if (too_big) {
        r->st = ZU_ERR_OUTPUT_LIMIT;      /* delivers nothing, as zukomp */
    }
}

static uint32_t zu_fuzz_crc32c(const uint8_t *p, size_t n)
{
    uint32_t c = 0xffffffffu;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++) {
            c = (c >> 1) ^ (0x82f63b78u & (0u - (c & 1u)));
        }
    }
    return ~c;
}

static uint32_t zu_fuzz_snappy_mask(uint32_t crc)
{
    return ((crc >> 15) | (crc << 17)) + 0xa282ead8u;
}

/* The chunk walker. On a refusal, r holds every chunk decoded before the
   faulty one, which is all a decoder may have delivered. */
static void zu_fuzz_ref_snappy_frame(const uint8_t *data, size_t size,
                                     zu_fuzz_run *r)
{
    static const uint8_t id[6] = { 's', 'N', 'a', 'P', 'p', 'Y' };
    static uint8_t chunk[65536];
    memset(r, 0, sizeof(*r));
    r->st = ZU_ERR_INVALID_DATA;
    size_t i = 0;
    int seen_id = 0;
    while (i < size) {
        if (size - i < 4) {
            return;                                 /* cut header */
        }
        const uint8_t type = data[i];
        const size_t clen = (size_t) data[i + 1] | ((size_t) data[i + 2] << 8) |
                            ((size_t) data[i + 3] << 16);
        i += 4;
        if (size - i < clen) {
            return;                                 /* cut body */
        }
        const uint8_t *body = data + i;
        i += clen;
        if (!seen_id && type != 0xff) {
            return;
        }
        if (type == 0xff) {
            if (clen != 6 || memcmp(body, id, 6) != 0) {
                return;
            }
            seen_id = 1;
            continue;
        }
        if (type >= 0x80) {
            continue;                               /* skippable, padding */
        }
        if (type > 0x01 || clen < 4) {
            return;                                 /* reserved, unskippable */
        }
        const uint32_t want = (uint32_t) body[0] | ((uint32_t) body[1] << 8) |
                              ((uint32_t) body[2] << 16) |
                              ((uint32_t) body[3] << 24);
        size_t got = clen - 4;
        if (type == 0x00) {
            if (clen - 4 > 76490) {
                r->st = ZU_ERR_UNSUPPORTED;
                return;
            }
            int too_big = 0;
            if (!zu_fuzz_snappy_block(body + 4, clen - 4, chunk, sizeof(chunk),
                                      &got, &too_big)) {
                return;
            }
        } else {
            if (got > sizeof(chunk)) {
                return;
            }
            if (got > 0) {
                memcpy(chunk, body + 4, got);
            }
        }
        if (zu_fuzz_snappy_mask(zu_fuzz_crc32c(chunk, got)) != want) {
            r->st = ZU_ERR_CHECKSUM;
            return;
        }
        if (got > ZU_FUZZ_MAX_OUTPUT - r->len) {
            size_t fit = ZU_FUZZ_MAX_OUTPUT - r->len;
            zu_fuzz_reserve(r, fit);
            memcpy(r->out + r->len, chunk, fit);
            r->len += fit;
            r->st = ZU_ERR_OUTPUT_LIMIT;
            return;
        }
        zu_fuzz_reserve(r, got);
        if (got > 0) {
            memcpy(r->out + r->len, chunk, got);
        }
        r->len += got;
    }
    r->st = ZU_OK;
}

#endif /* ZU_FUZZ_SNAPPY_REF_H */
