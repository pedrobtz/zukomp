/* snappy-raw and snappy-frame (#173, design 22 decision 35).
 *
 * The raw format is the block of Google's format_description.txt: a varint
 * of the uncompressed length, then literals and copies. carquet's C codec
 * (src/vendor/snappy, tools/vendor/manifest.tsv) encodes and decodes one
 * whole block; this file drives it through the core's streaming vtable and
 * implements the framing format (framing_format.txt) itself: a stream
 * identifier, then compressed and uncompressed chunks of at most 64 KiB of
 * data, each with the masked CRC-32C of its uncompressed bytes, and
 * padding and reserved chunks a decoder skips or refuses.
 *
 * snappy-raw is lz4-block's shape. A block cannot be compressed until all
 * of it is known (its length leads it), and carquet decodes only a whole
 * block, so both directions gather their input until ZU_FINISH and run once.
 * Decoding allocates the length the block declares, but never on the
 * block's word alone: the declared length must fit max_output, agree with
 * ZU_DEC_EXPECTED_SIZE, and be one the format can produce from the bytes
 * given (no element yields more than 64 bytes from 3, so a valid block
 * never declares more than 22 bytes per input byte). The gather is bounded
 * by the length too (#186): the checks more input cannot change run as soon
 * as the length's bytes are in, and no byte is held past the most a valid
 * block of that length can occupy (6 per decoded byte), so max_output
 * bounds the input held as well as the output.
 *
 * snappy-frame streams. A chunk holds at most 64 KiB of data, so the
 * encoder stages one chunk and the decoder one chunk's body and one chunk's
 * output, and memory is bounded whatever the stream. The format has no
 * end-of-stream marker -- "the stream ends when the file ends" -- so the
 * decoder ends only at ZU_FINISH, at a chunk boundary, after a stream
 * identifier; a stream identifier later in the stream is part of it, as
 * the format says, so ZU_DEC_CONCAT_MEMBERS and ZU_DEC_REJECT_TRAILING have
 * nothing to act on. A cut anywhere inside a chunk is ZU_ERR_TRUNCATED
 * (design 7: the decoder parses the whole frame structure, so it sees the
 * cut); a cut at a chunk boundary is a valid shorter stream, which only the
 * caller's expected size can catch -- and so is no input at all, which the
 * reference decoders read as an empty stream.
 *
 * Every function here is pure C with no mutable static, so it keeps the
 * thread contract of zukomp.h (design 19). */
#include <stdlib.h>
#include <string.h>

#include "snappy.h"     /* carquet's, src/vendor/snappy/ */
#include "zu_internal.h"

/* The uncompressed length is a 32-bit varint, so this is the largest block
   either direction handles. */
#define ZU_INT_SNAPPY_LEN_MAX ((uint64_t) 0xFFFFFFFFu)

/* At most this many decoded bytes per input byte in a valid block: a 3-byte
   copy yields at most 64 bytes, every other element less per byte, and the
   length varint yields none. 64 / 3 < 22. */
#define ZU_INT_SNAPPY_RATIO ((uint64_t) 22)

/* At most this many input bytes per decoded byte in a valid block (#186).
   A literal of n bytes costs its tag, up to four length bytes and n, so at
   most 5 + n, which is 6n for the one-byte literal whose length takes all
   four (the format does not ask for the shortest length that holds n, and
   carquet and Google's decoder take any). A copy costs 2, 3 or 5 bytes and
   yields at least 1 (4 for the 2-byte form). No element yields nothing, and
   the decoder stops when the declared length is reached and refuses what
   is left. So a block declaring len bytes in a `used`-byte length is at
   most used + 6 * len bytes, exactly that for len such literals. */
#define ZU_INT_SNAPPY_COST ((uint64_t) 6)

/* The framing format's limit on a chunk's uncompressed data. */
#define ZU_INT_SNAPPY_CHUNK ((size_t) 65536)

/* The largest compressed chunk body this decoder accepts: what carquet's
   (and Google's) encoder can produce from 64 KiB, 32 + n + n / 6. The format
   allows a compressed body up to 2^24 - 5 bytes as long as it decodes to at
   most 64 KiB, but no encoder in use writes one, and the Go and Rust
   decoders refuse it too; a stream that has one needs something this build
   lacks, which design 7 calls unsupported rather than invalid. */
#define ZU_INT_SNAPPY_ENC_MAX ((size_t) (32 + 65536 + 65536 / 6))

/* A chunk's header (type, 24-bit length) and the masked CRC-32C that leads
   a data chunk. */
#define ZU_INT_SNAPPY_HDR 4
#define ZU_INT_SNAPPY_CRC 4

static const uint8_t zu_int_snappy_magic[10] = {
    0xFF, 0x06, 0x00, 0x00, 0x73, 0x4E, 0x61, 0x50, 0x70, 0x59  /* sNaPpY */
};

/* -- CRC-32C (Castagnoli, reflected 0x82F63B78; RFC 3720 section B.4) ---- */

static const uint32_t zu_int_crc32c_table[256] = {
    0x00000000u, 0xF26B8303u, 0xE13B70F7u, 0x1350F3F4u,
    0xC79A971Fu, 0x35F1141Cu, 0x26A1E7E8u, 0xD4CA64EBu,
    0x8AD958CFu, 0x78B2DBCCu, 0x6BE22838u, 0x9989AB3Bu,
    0x4D43CFD0u, 0xBF284CD3u, 0xAC78BF27u, 0x5E133C24u,
    0x105EC76Fu, 0xE235446Cu, 0xF165B798u, 0x030E349Bu,
    0xD7C45070u, 0x25AFD373u, 0x36FF2087u, 0xC494A384u,
    0x9A879FA0u, 0x68EC1CA3u, 0x7BBCEF57u, 0x89D76C54u,
    0x5D1D08BFu, 0xAF768BBCu, 0xBC267848u, 0x4E4DFB4Bu,
    0x20BD8EDEu, 0xD2D60DDDu, 0xC186FE29u, 0x33ED7D2Au,
    0xE72719C1u, 0x154C9AC2u, 0x061C6936u, 0xF477EA35u,
    0xAA64D611u, 0x580F5512u, 0x4B5FA6E6u, 0xB93425E5u,
    0x6DFE410Eu, 0x9F95C20Du, 0x8CC531F9u, 0x7EAEB2FAu,
    0x30E349B1u, 0xC288CAB2u, 0xD1D83946u, 0x23B3BA45u,
    0xF779DEAEu, 0x05125DADu, 0x1642AE59u, 0xE4292D5Au,
    0xBA3A117Eu, 0x4851927Du, 0x5B016189u, 0xA96AE28Au,
    0x7DA08661u, 0x8FCB0562u, 0x9C9BF696u, 0x6EF07595u,
    0x417B1DBCu, 0xB3109EBFu, 0xA0406D4Bu, 0x522BEE48u,
    0x86E18AA3u, 0x748A09A0u, 0x67DAFA54u, 0x95B17957u,
    0xCBA24573u, 0x39C9C670u, 0x2A993584u, 0xD8F2B687u,
    0x0C38D26Cu, 0xFE53516Fu, 0xED03A29Bu, 0x1F682198u,
    0x5125DAD3u, 0xA34E59D0u, 0xB01EAA24u, 0x42752927u,
    0x96BF4DCCu, 0x64D4CECFu, 0x77843D3Bu, 0x85EFBE38u,
    0xDBFC821Cu, 0x2997011Fu, 0x3AC7F2EBu, 0xC8AC71E8u,
    0x1C661503u, 0xEE0D9600u, 0xFD5D65F4u, 0x0F36E6F7u,
    0x61C69362u, 0x93AD1061u, 0x80FDE395u, 0x72966096u,
    0xA65C047Du, 0x5437877Eu, 0x4767748Au, 0xB50CF789u,
    0xEB1FCBADu, 0x197448AEu, 0x0A24BB5Au, 0xF84F3859u,
    0x2C855CB2u, 0xDEEEDFB1u, 0xCDBE2C45u, 0x3FD5AF46u,
    0x7198540Du, 0x83F3D70Eu, 0x90A324FAu, 0x62C8A7F9u,
    0xB602C312u, 0x44694011u, 0x5739B3E5u, 0xA55230E6u,
    0xFB410CC2u, 0x092A8FC1u, 0x1A7A7C35u, 0xE811FF36u,
    0x3CDB9BDDu, 0xCEB018DEu, 0xDDE0EB2Au, 0x2F8B6829u,
    0x82F63B78u, 0x709DB87Bu, 0x63CD4B8Fu, 0x91A6C88Cu,
    0x456CAC67u, 0xB7072F64u, 0xA457DC90u, 0x563C5F93u,
    0x082F63B7u, 0xFA44E0B4u, 0xE9141340u, 0x1B7F9043u,
    0xCFB5F4A8u, 0x3DDE77ABu, 0x2E8E845Fu, 0xDCE5075Cu,
    0x92A8FC17u, 0x60C37F14u, 0x73938CE0u, 0x81F80FE3u,
    0x55326B08u, 0xA759E80Bu, 0xB4091BFFu, 0x466298FCu,
    0x1871A4D8u, 0xEA1A27DBu, 0xF94AD42Fu, 0x0B21572Cu,
    0xDFEB33C7u, 0x2D80B0C4u, 0x3ED04330u, 0xCCBBC033u,
    0xA24BB5A6u, 0x502036A5u, 0x4370C551u, 0xB11B4652u,
    0x65D122B9u, 0x97BAA1BAu, 0x84EA524Eu, 0x7681D14Du,
    0x2892ED69u, 0xDAF96E6Au, 0xC9A99D9Eu, 0x3BC21E9Du,
    0xEF087A76u, 0x1D63F975u, 0x0E330A81u, 0xFC588982u,
    0xB21572C9u, 0x407EF1CAu, 0x532E023Eu, 0xA145813Du,
    0x758FE5D6u, 0x87E466D5u, 0x94B49521u, 0x66DF1622u,
    0x38CC2A06u, 0xCAA7A905u, 0xD9F75AF1u, 0x2B9CD9F2u,
    0xFF56BD19u, 0x0D3D3E1Au, 0x1E6DCDEEu, 0xEC064EEDu,
    0xC38D26C4u, 0x31E6A5C7u, 0x22B65633u, 0xD0DDD530u,
    0x0417B1DBu, 0xF67C32D8u, 0xE52CC12Cu, 0x1747422Fu,
    0x49547E0Bu, 0xBB3FFD08u, 0xA86F0EFCu, 0x5A048DFFu,
    0x8ECEE914u, 0x7CA56A17u, 0x6FF599E3u, 0x9D9E1AE0u,
    0xD3D3E1ABu, 0x21B862A8u, 0x32E8915Cu, 0xC083125Fu,
    0x144976B4u, 0xE622F5B7u, 0xF5720643u, 0x07198540u,
    0x590AB964u, 0xAB613A67u, 0xB831C993u, 0x4A5A4A90u,
    0x9E902E7Bu, 0x6CFBAD78u, 0x7FAB5E8Cu, 0x8DC0DD8Fu,
    0xE330A81Au, 0x115B2B19u, 0x020BD8EDu, 0xF0605BEEu,
    0x24AA3F05u, 0xD6C1BC06u, 0xC5914FF2u, 0x37FACCF1u,
    0x69E9F0D5u, 0x9B8273D6u, 0x88D28022u, 0x7AB90321u,
    0xAE7367CAu, 0x5C18E4C9u, 0x4F48173Du, 0xBD23943Eu,
    0xF36E6F75u, 0x0105EC76u, 0x12551F82u, 0xE03E9C81u,
    0x34F4F86Au, 0xC69F7B69u, 0xD5CF889Du, 0x27A40B9Eu,
    0x79B737BAu, 0x8BDCB4B9u, 0x988C474Du, 0x6AE7C44Eu,
    0xBE2DA0A5u, 0x4C4623A6u, 0x5F16D052u, 0xAD7D5351u
};

static uint32_t zu_int_crc32c(const uint8_t *p, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        c = zu_int_crc32c_table[(c ^ p[i]) & 0xFFu] ^ (c >> 8);
    }
    return c ^ 0xFFFFFFFFu;
}

/* framing_format.txt section 3: rotate right by 15, add a constant. */
static uint32_t zu_int_snappy_mask(uint32_t crc)
{
    return ((crc >> 15) | (crc << 17)) + 0xA282EAD8u;
}

static uint32_t zu_int_le32(const uint8_t *p)
{
    return (uint32_t) p[0] | ((uint32_t) p[1] << 8) |
           ((uint32_t) p[2] << 16) | ((uint32_t) p[3] << 24);
}

static void zu_int_put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t) v;
    p[1] = (uint8_t) (v >> 8);
    p[2] = (uint8_t) (v >> 16);
    p[3] = (uint8_t) (v >> 24);
}

/* The block's leading varint: at most five bytes, the fifth below 16 so the
   value fits 32 bits, as Google's decoder reads it. Returns ZU_OK with the
   value and its length, ZU_ERR_TRUNCATED when the bytes end inside it, and
   ZU_ERR_INVALID_DATA when it runs past five bytes or 32 bits. */
static zu_status zu_int_snappy_varint(const uint8_t *p, size_t n,
                                      uint32_t *value, size_t *used)
{
    /* The driver refuses a NULL input with a nonzero size before any codec
       sees it (zu_stream.c), so a NULL here comes with n == 0; said here
       too, so the loop below never reads through one. */
    if (p == NULL) {
        return (n == 0) ? ZU_ERR_TRUNCATED : ZU_ERR_INVALID_ARGUMENT;
    }
    uint32_t v = 0;
    for (size_t i = 0; i < 5; i++) {
        if (i == n) {
            return ZU_ERR_TRUNCATED;
        }
        const uint32_t b = p[i];
        if (i == 4 && b >= 16) {
            return ZU_ERR_INVALID_DATA;
        }
        v |= (b & 0x7Fu) << (7 * i);
        if (b < 0x80u) {
            *value = v;
            *used = i + 1;
            return ZU_OK;
        }
    }
    return ZU_ERR_INVALID_DATA;
}

/* -- state --------------------------------------------------------------- */

typedef struct {
    int       encoder;
    int       frame;

    /* Staging: bytes produced but not yet delivered. */
    uint8_t  *stage;
    size_t    stage_cap;
    size_t    stage_len;
    size_t    stage_pos;
    int       done;

    /* snappy-raw: input gathered until ZU_FINISH */
    uint8_t  *in;
    size_t    in_cap;
    size_t    in_len;
    uint64_t  max_output;
    int       has_expected;
    uint64_t  expected;

    /* snappy-frame encoder: the chunk being filled */
    uint8_t  *chunk;
    size_t    chunk_len;
    int       started;          /* stream identifier staged */

    /* snappy-frame decoder */
    int       seen_id;          /* a stream identifier has been read */
    uint8_t   hdr[ZU_INT_SNAPPY_HDR];
    size_t    hdr_n;            /* header bytes read; 0 between chunks */
    int       in_body;          /* reading (or skipping) a chunk's body */
    uint8_t   ctype;
    size_t    clen;             /* the body's length, from the header */
    size_t    body_n;           /* body bytes read or skipped so far */
    uint8_t  *body;             /* a data chunk's body, CRC first */

    /* The largest stage or gathered-input allocation asked for, granted or
       not: what zu_int_snappy_largest_request() reports to a test (#190).
       Per handle, so the thread contract holds. */
    size_t    asked;
} snappy_state;

static void snappy_free(void *st)
{
    snappy_state *s = st;
    if (s == NULL) {
        return;
    }
    free(s->stage);
    free(s->in);
    free(s->chunk);
    free(s->body);
    free(s);
}

static void zu_int_snappy_clear(snappy_state *s)
{
    s->stage_len = s->stage_pos = 0;
    s->done      = 0;
    s->in_len    = 0;
    s->chunk_len = 0;
    s->started   = 0;
    s->seen_id   = 0;
    s->hdr_n     = 0;
    s->in_body   = 0;
    s->ctype     = 0;
    s->clen      = 0;
    s->body_n    = 0;
}

static zu_status zu_int_snappy_new(void **out, int encoder, int frame,
                                   const zu_decoder_opts *d)
{
    if (out == NULL) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    snappy_state *s = calloc(1, sizeof(*s));
    if (s == NULL) {
        return ZU_ERR_MEMORY;
    }
    s->encoder = encoder;
    s->frame   = frame;
    if (d != NULL) {
        s->max_output   = d->max_output;
        s->has_expected = (d->flags & ZU_DEC_EXPECTED_SIZE) != 0;
        s->expected     = d->expected_size;
    }
    *out = s;
    return ZU_OK;
}

/* Moves staged bytes into the caller's window. Returns non-zero once the
   stage is empty. */
static int zu_int_snappy_drain(snappy_state *s, zu_buffer *buf)
{
    size_t pending = s->stage_len - s->stage_pos;
    size_t room    = buf->dst_size - buf->dst_pos;
    size_t n       = (pending < room) ? pending : room;
    if (n > 0) {
        memcpy(buf->dst + buf->dst_pos, s->stage + s->stage_pos, n);
        buf->dst_pos += n;
        s->stage_pos += n;
    }
    if (s->stage_pos == s->stage_len) {
        s->stage_pos = s->stage_len = 0;
        return 1;
    }
    return 0;
}

/* realloc(), noting the request first for zu_int_snappy_largest_request(). */
static void *zu_int_snappy_realloc(snappy_state *s, void *p, size_t n)
{
    if (n > s->asked) {
        s->asked = n;
    }
    return realloc(p, n);
}

static zu_status zu_int_snappy_stage(snappy_state *s, size_t n)
{
    if (n > s->stage_cap) {
        uint8_t *p = zu_int_snappy_realloc(s, s->stage, (n == 0) ? 1 : n);
        if (p == NULL) {
            return ZU_ERR_MEMORY;
        }
        s->stage = p;
        s->stage_cap = n;
    }
    return ZU_OK;
}

/* carquet's bound, checked: 32 + n + n / 6. */
static zu_status zu_int_snappy_raw_bound(size_t n, size_t *out)
{
    if ((uint64_t) n > ZU_INT_SNAPPY_LEN_MAX) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    size_t b;
    if (zu_int_add(n, n / 6, &b) != ZU_OK || zu_int_add(b, 32, &b) != ZU_OK) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    *out = b;
    return ZU_OK;
}

/* -- snappy-raw ----------------------------------------------------------- */

static zu_status raw_encoder_new(void **out, const zu_encoder_opts *o)
{
    if (o == NULL) { return ZU_ERR_INVALID_ARGUMENT; }
    return zu_int_snappy_new(out, 1, 0, NULL);
}

static zu_status raw_decoder_new(void **out, const zu_decoder_opts *o)
{
    if (o == NULL) { return ZU_ERR_INVALID_ARGUMENT; }
    return zu_int_snappy_new(out, 0, 0, o);
}

static zu_status raw_encoder_reset(void *st, const zu_encoder_opts *o)
{
    (void) o;      /* no level axis: nothing in the options to take */
    snappy_state *s = st;
    if (s == NULL) { return ZU_ERR_INVALID_ARGUMENT; }
    zu_int_snappy_clear(s);
    return ZU_OK;
}

static zu_status raw_decoder_reset(void *st, const zu_decoder_opts *o)
{
    snappy_state *s = st;
    if (s == NULL) { return ZU_ERR_INVALID_ARGUMENT; }
    if (o != NULL) {
        s->max_output   = o->max_output;
        s->has_expected = (o->flags & ZU_DEC_EXPECTED_SIZE) != 0;
        s->expected     = o->expected_size;
    }
    zu_int_snappy_clear(s);
    return ZU_OK;
}

static zu_status zu_int_snappy_raw_admit(const snappy_state *s,
                                         const uint8_t *head, size_t head_n,
                                         size_t n, int whole, uint32_t *len,
                                         uint64_t *in_max);

/* Appends what the caller offered to the gathered input. The encoder takes
   at most 2^32 - 1 bytes, the most the length varint can carry. The decoder
   admits the block's length before taking anything once the length's bytes
   are in (#186): a length max_output or the expected size refuses is
   refused on the call that completes it, not at ZU_FINISH after every byte
   offered was copied, and no byte is held past the most a valid block of
   that length can occupy -- which is also where the buffer stops growing. */
static zu_status zu_int_snappy_gather(snappy_state *s, zu_buffer *buf)
{
    size_t avail = buf->src_size - buf->src_pos;
    if (avail == 0) {
        return ZU_OK;
    }
    size_t need;
    zu_status st = zu_int_add(s->in_len, avail, &need);
    if (st != ZU_OK) { return st; }
    uint64_t most = UINT64_MAX;     /* the input a valid block can occupy */
    if (s->encoder) {
        if ((uint64_t) need > ZU_INT_SNAPPY_LEN_MAX) {
            return ZU_ERR_INVALID_ARGUMENT;
        }
    } else {
        /* The length's bytes, at most five: those held, then those
           offered. */
        uint8_t head[5];
        size_t h = 0;
        for (; h < sizeof(head) && h < s->in_len; h++) {
            head[h] = s->in[h];
        }
        for (size_t i = 0; h < sizeof(head) && i < avail; i++) {
            head[h++] = buf->src[buf->src_pos + i];
        }
        uint32_t len;
        st = zu_int_snappy_raw_admit(s, head, h, need, 0, &len, &most);
        if (st == ZU_ERR_TRUNCATED) {
            most = UINT64_MAX;      /* the length is not all here yet */
        } else if (st != ZU_OK) {
            return st;
        }
    }
    if (need > s->in_cap) {
        size_t next;
        st = zu_int_grow(s->in_cap, need - s->in_cap, &next);
        if (st != ZU_OK) { return st; }
        if ((uint64_t) next > most) {
            next = (size_t) most;   /* need <= most: admit checked it */
        }
        uint8_t *bigger = zu_int_snappy_realloc(s, s->in, next);
        if (bigger == NULL) { return ZU_ERR_MEMORY; }
        s->in = bigger;
        s->in_cap = next;
    }
    memcpy(s->in + s->in_len, buf->src + buf->src_pos, avail);
    s->in_len    += avail;
    buf->src_pos += avail;
    return ZU_OK;
}

static void zu_int_snappy_drop_input(snappy_state *s)
{
    free(s->in);
    s->in = NULL;
    s->in_cap = s->in_len = 0;
}

static zu_status raw_encoder_process(void *st, zu_buffer *buf, zu_flush flush)
{
    snappy_state *s = st;
    if (s == NULL || buf == NULL) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    if (s->done) {
        return zu_int_snappy_drain(s, buf) ? ZU_STREAM_END : ZU_NEED_OUTPUT;
    }
    if (flush != ZU_FINISH) {
        /* ZU_FLUSH never gets here: the codec does not advertise it. */
        zu_status gs = zu_int_snappy_gather(s, buf);
        return (gs != ZU_OK) ? gs : ZU_NEED_INPUT;
    }

    static const uint8_t no_input[1] = { 0 };
    const size_t avail_in  = buf->src_size - buf->src_pos;
    const size_t avail_out = buf->dst_size - buf->dst_pos;
    size_t bound, written = 0;

    /* One-shot: nothing gathered and the caller's window fits the worst
       case, so compress straight from their input into their output. */
    if (s->in_len == 0 &&
        zu_int_snappy_raw_bound(avail_in, &bound) == ZU_OK &&
        avail_out >= bound) {
        const uint8_t *src = (avail_in == 0 || buf->src == NULL)
                           ? no_input : buf->src + buf->src_pos;
        if (carquet_snappy_compress(src, avail_in, buf->dst + buf->dst_pos,
                                    bound, &written) != CARQUET_OK) {
            return ZU_ERR_INTERNAL;
        }
        buf->src_pos += avail_in;
        buf->dst_pos += written;
        s->done = 1;
        return ZU_STREAM_END;
    }

    zu_status gs = zu_int_snappy_gather(s, buf);
    if (gs != ZU_OK) { return gs; }
    gs = zu_int_snappy_raw_bound(s->in_len, &bound);
    if (gs != ZU_OK) { return gs; }
    gs = zu_int_snappy_stage(s, bound);
    if (gs != ZU_OK) { return gs; }
    if (carquet_snappy_compress((s->in_len == 0) ? no_input : s->in, s->in_len,
                                s->stage, bound, &written) != CARQUET_OK) {
        return ZU_ERR_INTERNAL;
    }
    s->stage_len = written;
    s->stage_pos = 0;
    s->done = 1;
    zu_int_snappy_drop_input(s);
    return zu_int_snappy_drain(s, buf) ? ZU_STREAM_END : ZU_NEED_OUTPUT;
}

/* Every check on a block's declared length that can be made before
   allocating for it. The length is read from head[0, head_n), the block's
   first bytes (all of them, or at least five); n is how many bytes the
   block has so far, and `whole` says that no more will come. Until then the
   expansion bound waits, since more bytes would raise it; every other check
   gives the same answer however many follow, which is what lets the gather
   run them early (#186). *in_max, when given, receives the most input a
   valid block of this length can occupy. */
static zu_status zu_int_snappy_raw_admit(const snappy_state *s,
                                         const uint8_t *head, size_t head_n,
                                         size_t n, int whole, uint32_t *len,
                                         uint64_t *in_max)
{
    size_t used;
    zu_status st = zu_int_snappy_varint(head, head_n, len, &used);
    if (st != ZU_OK) {
        /* No bytes, or bytes that end inside the length: the one field a
           raw block has, arriving short (design 7) -- or, during the
           gather, not here yet. */
        return st;
    }
    if (s->has_expected) {
        if (s->max_output != 0 && s->expected > s->max_output) {
            return ZU_ERR_OUTPUT_LIMIT;
        }
        if ((uint64_t) *len != s->expected) {
            return ZU_ERR_INVALID_DATA;
        }
    }
    if (s->max_output != 0 && (uint64_t) *len > s->max_output) {
        return ZU_ERR_OUTPUT_LIMIT;
    }
    if (whole && (uint64_t) *len > ZU_INT_SNAPPY_RATIO * (uint64_t) n) {
        return ZU_ERR_INVALID_DATA;   /* more than these bytes can encode */
    }
    const uint64_t most =
        (uint64_t) used + ZU_INT_SNAPPY_COST * (uint64_t) *len;
    if ((uint64_t) n > most) {
        return ZU_ERR_INVALID_DATA;   /* more than a block this long holds */
    }
    if (in_max != NULL) {
        *in_max = most;
    }
    /* A 32-bit length always fits a size_t of 32 bits or more, so this
       test exists only where size_t is narrower; written as a comparison
       it is always false elsewhere, which GCC's -Wtype-limits reports. */
#if SIZE_MAX < UINT32_MAX
    if (*len > SIZE_MAX) {
        return ZU_ERR_INVALID_DATA;
    }
#endif
    return ZU_OK;
}

static zu_status raw_decoder_process(void *st, zu_buffer *buf, zu_flush flush)
{
    snappy_state *s = st;
    if (s == NULL || buf == NULL) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    if (s->done) {
        return zu_int_snappy_drain(s, buf) ? ZU_STREAM_END : ZU_NEED_OUTPUT;
    }
    if (flush != ZU_FINISH) {
        zu_status gs = zu_int_snappy_gather(s, buf);
        return (gs != ZU_OK) ? gs : ZU_NEED_INPUT;
    }

    uint8_t one[1];
    uint32_t len = 0;
    size_t got = 0;
    zu_status rc;

    /* One-shot: nothing gathered, so decode from the caller's input, and
       straight into their window if it holds the whole block. */
    if (s->in_len == 0) {
        const size_t avail_in  = buf->src_size - buf->src_pos;
        const size_t avail_out = buf->dst_size - buf->dst_pos;
        const uint8_t *src = zu_int_cat(buf->src, buf->src_pos);
        rc = zu_int_snappy_raw_admit(s, src, avail_in, avail_in, 1, &len,
                                     NULL);
        if (rc != ZU_OK) { return rc; }
        if (avail_out >= (size_t) len) {
            uint8_t *dst = (len == 0 || buf->dst == NULL)
                         ? one : buf->dst + buf->dst_pos;
            if (carquet_snappy_decompress(src, avail_in, dst, (size_t) len,
                                          &got) != CARQUET_OK ||
                got != (size_t) len) {
                return ZU_ERR_INVALID_DATA;
            }
            buf->src_pos += avail_in;
            buf->dst_pos += got;
            s->done = 1;
            return ZU_STREAM_END;
        }
    }

    rc = zu_int_snappy_gather(s, buf);
    if (rc != ZU_OK) { return rc; }
    rc = zu_int_snappy_raw_admit(s, s->in, s->in_len, s->in_len, 1, &len,
                                 NULL);
    if (rc != ZU_OK) { return rc; }
    rc = zu_int_snappy_stage(s, (size_t) len);
    if (rc != ZU_OK) { return rc; }
    if (carquet_snappy_decompress(s->in, s->in_len,
                                  (len == 0) ? one : s->stage, (size_t) len,
                                  &got) != CARQUET_OK ||
        got != (size_t) len) {
        return ZU_ERR_INVALID_DATA;
    }
    s->stage_len = got;
    s->stage_pos = 0;
    s->done = 1;
    zu_int_snappy_drop_input(s);
    return zu_int_snappy_drain(s, buf) ? ZU_STREAM_END : ZU_NEED_OUTPUT;
}

static zu_status raw_bound(int32_t level, size_t n, size_t *out)
{
    (void) level;
    if (out == NULL) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    return zu_int_snappy_raw_bound(n, out);
}

/* -- snappy-frame: encoder ------------------------------------------------ */

static zu_status frame_encoder_new(void **out, const zu_encoder_opts *o)
{
    if (o == NULL) { return ZU_ERR_INVALID_ARGUMENT; }
    zu_status st = zu_int_snappy_new(out, 1, 1, NULL);
    if (st != ZU_OK) { return st; }
    snappy_state *s = *out;
    s->chunk = malloc(ZU_INT_SNAPPY_CHUNK);
    if (s->chunk == NULL ||
        zu_int_snappy_stage(s, ZU_INT_SNAPPY_HDR + ZU_INT_SNAPPY_CRC +
                               ZU_INT_SNAPPY_ENC_MAX) != ZU_OK) {
        snappy_free(s);
        *out = NULL;
        return ZU_ERR_MEMORY;
    }
    return ZU_OK;
}

static zu_status frame_encoder_reset(void *st, const zu_encoder_opts *o)
{
    (void) o;
    snappy_state *s = st;
    if (s == NULL) { return ZU_ERR_INVALID_ARGUMENT; }
    zu_int_snappy_clear(s);
    return ZU_OK;
}

/* Stages the chunk being filled as one data chunk: compressed when that
   saves at least an eighth, as the Go and Python framing encoders decide,
   and uncompressed otherwise. */
static zu_status zu_int_snappy_emit_chunk(snappy_state *s)
{
    const size_t n = s->chunk_len;
    uint8_t *out = s->stage;
    uint8_t *data = out + ZU_INT_SNAPPY_HDR + ZU_INT_SNAPPY_CRC;
    size_t c = 0;
    if (carquet_snappy_compress(s->chunk, n, data, ZU_INT_SNAPPY_ENC_MAX,
                                &c) != CARQUET_OK) {
        return ZU_ERR_INTERNAL;
    }
    uint8_t type = 0x00;
    if (c >= n - n / 8) {
        type = 0x01;
        memcpy(data, s->chunk, n);
        c = n;
    }
    const size_t len = c + ZU_INT_SNAPPY_CRC;   /* < 2^24: c <= ENC_MAX */
    out[0] = type;
    out[1] = (uint8_t) len;
    out[2] = (uint8_t) (len >> 8);
    out[3] = (uint8_t) (len >> 16);
    zu_int_put_le32(out + ZU_INT_SNAPPY_HDR,
                    zu_int_snappy_mask(zu_int_crc32c(s->chunk, n)));
    s->stage_len = ZU_INT_SNAPPY_HDR + len;
    s->stage_pos = 0;
    s->chunk_len = 0;
    return ZU_OK;
}

static zu_status frame_encoder_process(void *st, zu_buffer *buf, zu_flush flush)
{
    snappy_state *s = st;
    if (s == NULL || buf == NULL) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    for (;;) {
        if (!zu_int_snappy_drain(s, buf)) {
            return ZU_NEED_OUTPUT;
        }
        if (s->done) {
            return ZU_STREAM_END;
        }
        if (!s->started) {
            memcpy(s->stage, zu_int_snappy_magic, sizeof(zu_int_snappy_magic));
            s->stage_len = sizeof(zu_int_snappy_magic);
            s->stage_pos = 0;
            s->started = 1;
            continue;
        }
        size_t avail = buf->src_size - buf->src_pos;
        size_t room  = ZU_INT_SNAPPY_CHUNK - s->chunk_len;
        size_t n     = (avail < room) ? avail : room;
        if (n > 0) {
            memcpy(s->chunk + s->chunk_len, buf->src + buf->src_pos, n);
            s->chunk_len += n;
            buf->src_pos += n;
        }
        if (s->chunk_len == ZU_INT_SNAPPY_CHUNK) {
            zu_status es = zu_int_snappy_emit_chunk(s);
            if (es != ZU_OK) { return es; }
            continue;
        }
        /* All offered input is in the chunk, and the chunk is not full. */
        if (flush == ZU_RUN) {
            return ZU_NEED_INPUT;
        }
        if (s->chunk_len > 0) {
            zu_status es = zu_int_snappy_emit_chunk(s);
            if (es != ZU_OK) { return es; }
            continue;
        }
        if (flush == ZU_FLUSH) {
            return ZU_NEED_INPUT;   /* everything so far is on the wire */
        }
        s->done = 1;                /* ZU_FINISH, and nothing is left */
    }
}

static zu_status frame_bound(int32_t level, size_t n, size_t *out)
{
    (void) level;
    if (out == NULL) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    /* The stream identifier, then per chunk a header, a checksum and at
       most its own bytes, since a chunk that does not compress is stored. */
    size_t chunks = n / ZU_INT_SNAPPY_CHUNK + 1, b;
    if (zu_int_mul(chunks, ZU_INT_SNAPPY_HDR + ZU_INT_SNAPPY_CRC, &b) != ZU_OK ||
        zu_int_add(b, n, &b) != ZU_OK ||
        zu_int_add(b, sizeof(zu_int_snappy_magic), &b) != ZU_OK) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    *out = b;
    return ZU_OK;
}

/* -- snappy-frame: decoder ------------------------------------------------ */

static zu_status frame_decoder_new(void **out, const zu_decoder_opts *o)
{
    if (o == NULL) { return ZU_ERR_INVALID_ARGUMENT; }
    zu_status st = zu_int_snappy_new(out, 0, 1, o);
    if (st != ZU_OK) { return st; }
    snappy_state *s = *out;
    s->body = malloc(ZU_INT_SNAPPY_CRC + ZU_INT_SNAPPY_ENC_MAX);
    if (s->body == NULL || zu_int_snappy_stage(s, ZU_INT_SNAPPY_CHUNK) != ZU_OK) {
        snappy_free(s);
        *out = NULL;
        return ZU_ERR_MEMORY;
    }
    return ZU_OK;
}

static zu_status frame_decoder_reset(void *st, const zu_decoder_opts *o)
{
    (void) o;      /* the core enforces every limit the options carry */
    snappy_state *s = st;
    if (s == NULL) { return ZU_ERR_INVALID_ARGUMENT; }
    zu_int_snappy_clear(s);
    return ZU_OK;
}

/* A complete chunk header: what to do with the body that follows. */
static zu_status zu_int_snappy_header(snappy_state *s)
{
    s->ctype = s->hdr[0];
    s->clen  = (size_t) s->hdr[1] | ((size_t) s->hdr[2] << 8) |
               ((size_t) s->hdr[3] << 16);
    s->hdr_n = 0;
    s->body_n = 0;
    s->in_body = 1;
    if (!s->seen_id && s->ctype != 0xFF) {
        return ZU_ERR_INVALID_DATA;   /* must open with a stream identifier */
    }
    switch (s->ctype) {
    case 0xFF:                        /* stream identifier */
        return (s->clen == sizeof(zu_int_snappy_magic) - ZU_INT_SNAPPY_HDR)
               ? ZU_OK : ZU_ERR_INVALID_DATA;
    case 0x00:                        /* compressed data */
        if (s->clen <= ZU_INT_SNAPPY_CRC) {
            return ZU_ERR_INVALID_DATA;   /* a block is at least its length */
        }
        return (s->clen - ZU_INT_SNAPPY_CRC > ZU_INT_SNAPPY_ENC_MAX)
               ? ZU_ERR_UNSUPPORTED : ZU_OK;
    case 0x01:                        /* uncompressed data */
        return (s->clen < ZU_INT_SNAPPY_CRC ||
                s->clen - ZU_INT_SNAPPY_CRC > ZU_INT_SNAPPY_CHUNK)
               ? ZU_ERR_INVALID_DATA : ZU_OK;
    default:
        /* 0x02-0x7F are reserved and unskippable; 0x80-0xFD reserved and
           skippable, and 0xFE is padding, both skipped unread. */
        return (s->ctype < 0x80) ? ZU_ERR_INVALID_DATA : ZU_OK;
    }
}

/* A complete chunk body: check it, and stage what it decodes to. */
static zu_status zu_int_snappy_body(snappy_state *s)
{
    s->in_body = 0;
    if (s->ctype == 0xFF) {
        if (memcmp(s->body, zu_int_snappy_magic + ZU_INT_SNAPPY_HDR,
                   s->clen) != 0) {
            return ZU_ERR_INVALID_DATA;
        }
        s->seen_id = 1;
        return ZU_OK;
    }
    const uint32_t want = zu_int_le32(s->body);
    const uint8_t *data = s->body + ZU_INT_SNAPPY_CRC;
    const size_t n = s->clen - ZU_INT_SNAPPY_CRC;
    size_t got = n;
    if (s->ctype == 0x00) {
        uint32_t len = 0;
        size_t used;
        if (zu_int_snappy_varint(data, n, &len, &used) != ZU_OK ||
            (size_t) len > ZU_INT_SNAPPY_CHUNK) {
            return ZU_ERR_INVALID_DATA;
        }
        if (carquet_snappy_decompress(data, n, s->stage, (size_t) len,
                                      &got) != CARQUET_OK ||
            got != (size_t) len) {
            return ZU_ERR_INVALID_DATA;
        }
    } else if (n > 0) {
        memcpy(s->stage, data, n);
    }
    if (zu_int_snappy_mask(zu_int_crc32c(s->stage, got)) != want) {
        return ZU_ERR_CHECKSUM;
    }
    s->stage_len = got;
    s->stage_pos = 0;
    return ZU_OK;
}

static zu_status frame_decoder_process(void *st, zu_buffer *buf, zu_flush flush)
{
    snappy_state *s = st;
    if (s == NULL || buf == NULL) {
        return ZU_ERR_INVALID_ARGUMENT;
    }
    for (;;) {
        if (!zu_int_snappy_drain(s, buf)) {
            return ZU_NEED_OUTPUT;
        }
        if (s->done) {
            return ZU_STREAM_END;
        }
        const size_t avail = buf->src_size - buf->src_pos;
        if (avail == 0) {
            if (flush != ZU_FINISH) {
                return ZU_NEED_INPUT;
            }
            /* No more input. The stream may end only between chunks. That
               includes before the first: an empty input is an empty
               stream, as the Go, Rust and Python decoders read it and as
               python-snappy writes one -- nothing at all, not even the
               stream identifier, which this encoder does write. */
            if (!s->in_body && s->hdr_n == 0) {
                s->done = 1;
                return ZU_STREAM_END;
            }
            return ZU_ERR_TRUNCATED;
        }
        const uint8_t *src = buf->src + buf->src_pos;
        if (!s->in_body) {
            /* The header byte by byte: it may straddle any number of
               calls. */
            s->hdr[s->hdr_n++] = src[0];
            buf->src_pos++;
            if (s->hdr_n == ZU_INT_SNAPPY_HDR) {
                zu_status hs = zu_int_snappy_header(s);
                if (hs != ZU_OK) { return hs; }
                if (s->clen == 0) {
                    s->in_body = 0;   /* an empty skippable chunk */
                }
            }
            continue;
        }
        size_t left = s->clen - s->body_n;
        size_t n = (avail < left) ? avail : left;
        if (s->ctype < 0x80 || s->ctype == 0xFF) {
            memcpy(s->body + s->body_n, src, n);
        }
        s->body_n    += n;
        buf->src_pos += n;
        if (s->body_n == s->clen) {
            if (s->ctype >= 0x80 && s->ctype != 0xFF) {
                s->in_body = 0;       /* skipped */
                continue;
            }
            zu_status bs = zu_int_snappy_body(s);
            if (bs != ZU_OK) { return bs; }
        }
    }
}

/* -- vtables ------------------------------------------------------------- */

const zu_codec_vtable zu_int_codec_snappy_frame = {
    (uint32_t) sizeof(zu_codec_vtable),
    (uint32_t) ZU_CODEC_SNAPPY_FRAME,
    "snappy-frame",
    NULL,                 /* not an HTTP content-coding */
    "zukomp",
    0, 0, 0,              /* no level axis */
    ZU_CAN_ENCODE | ZU_CAN_DECODE | ZU_CAN_FLUSH,
    zu_int_snappy_magic, sizeof(zu_int_snappy_magic), 0, NULL,
    frame_encoder_new, frame_encoder_process, frame_encoder_reset, snappy_free,
    frame_decoder_new, frame_decoder_process, frame_decoder_reset, snappy_free,
    frame_bound,
    0, 0
};

const zu_codec_vtable zu_int_codec_snappy_raw = {
    (uint32_t) sizeof(zu_codec_vtable),
    (uint32_t) ZU_CODEC_SNAPPY_RAW,
    "snappy-raw",
    NULL,
    "zukomp",
    0, 0, 0,
    /* No ZU_CAN_FLUSH: a block cannot be emitted until all of it is known. */
    ZU_CAN_ENCODE | ZU_CAN_DECODE,
    NULL, 0, 0, NULL,     /* headerless, so never detectable (design 5) */
    raw_encoder_new, raw_encoder_process, raw_encoder_reset, snappy_free,
    raw_decoder_new, raw_decoder_process, raw_decoder_reset, snappy_free,
    raw_bound,
    0, 0
};

#ifndef ZU_INT_ARCHIVE
/* zu_internal.h. The vtable is told apart by its decoder, so a decoder of
   another codec, whose state is not a snappy_state, reads as 0. */
size_t zu_int_snappy_largest_request(const zu_decoder *d)
{
    const zu_codec_vtable *v = NULL;
    const snappy_state *s = zu_int_decoder_state(d, &v);
    if (s == NULL || v == NULL ||
        (v->decoder_process != raw_decoder_process &&
         v->decoder_process != frame_decoder_process)) {
        return 0;
    }
    return s->asked;
}
#endif
