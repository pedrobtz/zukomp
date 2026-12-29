# zukomp Design

**Status:** Draft 2 (supersedes the DEFLATE-only draft)
**Package:** `zukomp`
**Purpose:** A small, extensible byte-compression package for R: one codec-neutral API, one vendored codec today (miniz / DEFLATE family), room for more without an ABI break.
**Implementation:** Portable C99, vendored codec sources, no system libraries.
**Consumers:** R users directly; `zuhttp` and future `zu*` packages through a registered C-callable ABI.

---

## 1. What this package is

`zukomp` is a **codec registry with a uniform byte-in/byte-out API**, plus a first codec family implemented on vendored miniz.

The registry — not DEFLATE — is the product. DEFLATE is the first tenant.

```
        R user                      zuhttp / other packages
           |                                  |
   komp_compress()                    zukomp.h + C-callable
   komp_decompress()                          |
   komp_codecs()                              |
           +------------------+---------------+
                              |
                      zukomp core
             (registry, streams, limits, errors)
                              |
       +---------+------------+-----------+---------+
       |         |            |           |         |
   identity  deflate-raw    zlib        gzip     (future: brotli,
                                                  zstd, lz4, snappy)
```

Design consequences, in priority order:

1. **Adding a codec must not change the ABI.** Codecs are enum values behind a vtable, discovered at runtime.
2. **Codecs may live outside this package.** A satellite package can register a codec into the core at load time.
3. **Security properties live in the core, not the codec.** Output caps, ratio caps, and overflow checks are enforced by the stream driver so every codec inherits them.
4. **Nothing codec-specific leaks into a public name.** No `deflate_*` R functions, no `inflater`/`deflater` C types, no miniz types anywhere.

### Non-goals

ZIP/archive manipulation, tar, PNG, encryption, filesystem archive APIs, and a zlib-compatible ABI. A future `zuzip` may depend on `zukomp`; it will not expand this package.

*One exception, added after v1.* The static archive of §15 ships miniz's ZIP **reader** — a second compilation of the vendored `miniz.c`, linked into a `LinkingTo` consumer's own shared object — because `xlsxio` in `zuxlsx` is written against it. It is not exposed through the R API or the codec ABI, and `zukomp.so` still contains no ZIP code (criterion 14). Its hostile-input coverage is zukomp's, not only the consumer's: `fuzz_zip_reader` fuzzes it as the archive compiles it, and `tools/check-zip-reader.py` compares it with Python's `zipfile` over committed seeds (§20, §22 decision 27, [#37](https://github.com/pedrobtz/zukomp/issues/37)). Since #174 the archive carries the ZIP **writer** too (decision 34), and since #173 **zukomp's codecs**, behind an R-free `zukomp_static_api()` (decision 36): it is no longer a ZIP-only archive, but the ZIP layer is still outside the R API and the shared object.

*Amended 2026-12-30 (#208, decision 37): containers are in scope.* zuarchive's ZIP, tar and Compound File readers and writers joined zukomp for 0.3.0, as `archive_*()` in R and `zuarchive.h` in C. So "ZIP/archive manipulation, tar" is no longer a non-goal, and the exception's "not exposed through the R API" and "`zukomp.so` still contains no ZIP code" no longer hold: the shared object links miniz's ZIP layer, hidden (§15, criterion 14). The codec registry is unchanged: nothing of the archive layer is in `zukomp.h` or `zukomp_api_v1`. Encryption, PNG and a zlib-compatible ABI stay non-goals. The archive layer's own scope is zuarchive's design §2, kept as the appendix `design-zuarchive.md`.

---

## 2. Motivation

`zuhttp` needs `Content-Encoding: gzip` and `deflate` today, and `br` / `zstd` plausibly later. Vendoring codecs into `zuhttp` couples compression to HTTP, blocks reuse, and multiplies the security-update surface. Depending on system zlib adds a build dependency that defeats the point of a self-contained `zu*` family.

A separate foundational package gives: one place to vendor and update codec sources, one place to fuzz, one implementation loaded per R process, and a codec set that other `zu*` packages can query at runtime.

*Qualified 2026-09-22.* `zuhttp` reached the opposite conclusion, and for gzip and deflate its reasoning holds. Its D-7 (its §21.1, accepted in its first commit on 2026-09-07) links system zlib because zlib is present everywhere R runs — R itself requires it and Rtools ships it — so for those two codecs "a build dependency that defeats the point" does not describe `zuhttp`. The argument above still stands for codecs R does not ship, brotli and zstd, which `zuhttp` lists only as optional phase-3 work. It also stands for the ZIP container layer, which is what the family's one real consumer, `zuxlsx`, takes from zukomp (§15). Criterion 11 is deferred accordingly (§24).

---

## 3. The one-axis codec model

The earlier draft used two axes: an algorithm baked into the function name, and a `format` argument for the wrapper. That does not survive a second algorithm — and the codecs on the roadmap have the same wrapper/no-wrapper split, so the wrapper is not a DEFLATE peculiarity.

**Decision: wrapper variants are distinct codec identities.** One axis, one enum, one argument.

| id | ABI constant | sniffable | HTTP token | notes |
|---|---|---|---|---|
| `identity` | `ZU_CODEC_IDENTITY` | n/a | `identity` | pass-through; simplifies pipelines |
| `deflate-raw` | `ZU_CODEC_DEFLATE_RAW` | no | — | RFC 1951, no header/checksum |
| `zlib` | `ZU_CODEC_ZLIB` | weak | `deflate` | RFC 1950, Adler-32 |
| `gzip` | `ZU_CODEC_GZIP` | `1f 8b` | `gzip` | RFC 1952, CRC-32 + ISIZE |
| `brotli` | `ZU_CODEC_BROTLI` | **no** | `br` | future |
| `zstd` | `ZU_CODEC_ZSTD` | `28 b5 2f fd` | `zstd` | RFC 8878; built in since #55 (§11) |
| `lz4-frame` | `ZU_CODEC_LZ4_FRAME` | `04 22 4d 18` | — | LZ4 frame format; built in since #55 |
| `lz4-block` | `ZU_CODEC_LZ4_BLOCK` | no | — | one bare LZ4 block; distinct format; built in since #55 |
| `snappy-frame` | `ZU_CODEC_SNAPPY_FRAME` | `ff 06 00 00 sNaPpY` | — | future |
| `snappy-raw` | `ZU_CODEC_SNAPPY_RAW` | no | — | future; distinct format |

Two entries deserve emphasis because they shape the API:

- **Brotli has no magic bytes.** It joins raw DEFLATE in the un-sniffable bucket. Any "just detect it" story is wrong for the codec HTTP users will most want detected.
- **`Content-Encoding: deflate` is ambiguous in the wild** (some servers send raw DEFLATE). `zu_codec_from_content_encoding("deflate")` returns `ZU_CODEC_ZLIB`; the retry-as-raw policy belongs in `zuhttp`, not here.

### Codec numbering

```c
typedef enum {
    ZU_CODEC_NONE         = 0,   /* invalid / unknown */
    ZU_CODEC_IDENTITY     = 1,
    ZU_CODEC_DEFLATE_RAW  = 2,
    ZU_CODEC_ZLIB         = 3,
    ZU_CODEC_GZIP         = 4,
    /* 5..15 reserved: DEFLATE family */
    ZU_CODEC_BROTLI       = 16,
    ZU_CODEC_ZSTD         = 17,
    ZU_CODEC_LZ4_FRAME    = 18,
    ZU_CODEC_LZ4_BLOCK    = 19,
    ZU_CODEC_SNAPPY_FRAME = 20,
    ZU_CODEC_SNAPPY_RAW   = 21,
    /* 22..1023 reserved for zukomp */
    ZU_CODEC_VENDOR_BASE  = 1024 /* third-party registrations start here */
} zu_codec;
```

Values are permanent. A codec that is compiled out keeps its number and reports unavailable.

---

## 4. Compression levels

A single 0–9 scale with "conventional zlib expectations" is wrong across codecs: Brotli is 0–11, zstd runs roughly −7…22, LZ4 uses an *acceleration* factor where higher means faster, and Snappy has no level at all.

**Decision:**

- `level = NULL` (R) / `ZU_LEVEL_DEFAULT` (C) means *this codec's default*. This is the documented normal case.
- Integer levels are **codec-native** and validated against the codec's advertised `[level_min, level_max]`. `komp_codecs()` publishes the range.
- The abstract strings `"fast"`, `"default"`, `"best"` map per codec and are the portable way to express intent.
- No cross-codec numeric equivalence is claimed or implied. `level = 6` means different things for gzip and zstd, and that is fine because the codec is always named alongside it.
- Codecs without levels accept `NULL`, **all three abstract names**, and their single valid integer; any other integer is `ZU_ERR_INVALID_ARGUMENT`.

  *Amended during implementation.* This bullet originally accepted only `NULL`, `"default"` and the single valid integer, which contradicts the bullet above it: if `"best"` is an error on `identity`, then the abstract names are not a portable way to express intent and codec-agnostic code still has to special-case the level axis -- which is the whole thing they exist to avoid. On a codec with no level axis all three names denote the same thing, because the codec has exactly one behaviour, so all three resolve to the codec's default. Rejecting two of them bought no safety: nothing is misrepresented by saying "compress hard" to a codec that only knows one speed.

- The names resolve **in R**, and the C ABI gains no string level: `int32_t level` plus `ZU_LEVEL_DEFAULT` stays the whole of it. `"default"` is `ZU_LEVEL_DEFAULT`.

- **`"fast"` and `"best"` are declared by the codec, not derived from `[level_min, level_max]`.** The range is which integers are *accepted*, which is a different question from which ones mean "cheap" and "thorough". For the DEFLATE family level 0 is stored blocks, so `"fast"` resolved to `level_min` would return output *larger* than the input; for LZ4, whose level is an acceleration factor where higher means faster, the mapping is inverted outright and `"fast"` sits at `level_max`. Deriving either from the range would bake zlib's convention into the core -- the "DEFLATE is special" mistake in its purest form -- and would be wrong for a codec §4 already names. So `zu_codec_vtable` carries `level_fast` and `level_best`, `komp_codecs()` publishes them as columns, and a codec that leaves both 0 gets `level_default` for both.

- **zstd and LZ4, as built (#55).** zstd's range is libzstd's own, `ZSTD_minCLevel()` (-131072) to 22, default 3, with `"fast"` at 1 and `"best"` at 19: the negative levels trade ratio away steeply, and 20 to 22 are the levels the zstd tool gates behind `--ultra` because, with no size known in advance, they select windows up to 128 MiB that every decoder then has to allocate. Both LZ4 codecs take liblz4's frame-API scale rather than a bare acceleration factor: -65536 to 12, where 1 is the fast compressor (the default, and `"fast"`), 2 to 12 the HC compressor (`"best"` is 12), and a negative level `-n` is the fast compressor at acceleration `n + 1`. That is the scale the lz4 tool, Arrow and Parquet writers use, and it keeps HC reachable from `lz4-block` too, whose block format HC produces just as well. The inversion this section warned about is real -- it lives below zero -- and is the reason the names are declared rather than derived: `"fast"` is neither `level_min` nor `level_max`.

- Those two fields are **appended** to `zu_codec_vtable` and `zu_codec_info`, and are the first use of the `struct_size` forward-compatibility that §15 promises. `zu_register_codec()` now requires only the prefix the core actually dereferences (through `bound`) rather than the full current `sizeof`, so a satellite compiled against an older header still registers and simply does not advertise the names. `ZUKOMP_ABI_VERSION` is **not** bumped: no existing declaration changed meaning.

---

## 5. Detection (`codec = "auto"`)

Detection is a registry property, not a hardcoded gzip/zlib check.

Each codec may advertise either fixed magic bytes at a fixed offset, or a `sniff` callback for formats whose header is a validity predicate rather than a constant (zlib's CMF/FLG: `CM == 8`, `CINFO <= 7`, `(CMF << 8 | FLG) % 31 == 0`).

Rules:

1. Codecs with fixed magic are tested first, longest magic first.
2. Predicate sniffers (currently only zlib) are tested last, because a weak header check will happily accept arbitrary bytes.
3. If nothing matches: error `zukomp_undetectable_codec`. **`auto` never falls back to a headerless codec.** Raw DEFLATE, raw LZ4 blocks, raw Snappy and Brotli must be requested by name.
4. `zu_sniff()` is exposed so callers can detect without committing to decode.

---

## 6. Public R API

Prefix: **`komp_`**. Distinctive enough to avoid collision if several `zu*` packages are attached at once, short enough to type. (The C ABI uses `zu_`; see §14.)

### v1 surface

```r
komp_compress(x, codec = "gzip", level = NULL)

komp_decompress(
  x,
  codec      = "auto",
  max_output = getOption("zukomp.max_output", 1024^3),
  max_ratio  = getOption("zukomp.max_ratio", NULL)
)

komp_detect(x)        # -> codec id or NA_character_

komp_codecs()         # -> data.frame, the capability table
komp_codec_available(codec)

komp_info()           # package version, vendored source versions, build flags
```

`x` is a raw vector; the return is a raw vector. **Bytes in, bytes out is the whole contract.** Character input is not accepted in v1 — a `komp_compress_text(x, encoding = "UTF-8")` helper can come later without blurring the core.

`komp_codecs()` returns one row per registered codec:

```
id            character   "gzip"
available     logical
can_encode    logical
can_decode    logical
level_min     integer     NA if the codec has no levels
level_max     integer
level_default integer
level_fast    integer     where "fast" lands; declared by the codec (§4)
level_best    integer     where "best" lands; declared by the codec (§4)
detectable    logical
can_flush     logical     NA if unavailable; see below
content_encoding character  NA if not an HTTP content-coding
source        character   "zukomp" or the registering package
```

`can_flush` is the R-visible face of the vtable's `ZU_CAN_FLUSH` flag. It
belongs here rather than staying a C-only concern because a caller that
streams a request body needs to know whether "put the bytes on the wire
now" is available *before* it commits to a codec, and the C ABI already
publishes it through `zu_codec_info.flags` -- leaving it out of the table
made the R surface strictly less informative than the C one for no reason.

This function is the R-visible face of the registry and the reason the package can honestly call itself extensible. It is also the contract an HTTP client uses to build `Accept-Encoding` — see §16.

### Deferred to phase 2+

R-level streaming objects, file helpers, connection wrappers, dictionaries, `komp_compress_text()`. None of them change the v1 shape.

---

## 7. Error model

C returns status codes; **R constructs conditions**. The C layer never calls `Rf_error()` while holding heap state (§13).

```c
typedef enum {
    ZU_OK = 0,
    ZU_NEED_INPUT,          /* progress possible with more input */
    ZU_NEED_OUTPUT,         /* progress possible with more output room */
    ZU_STREAM_END,

    ZU_ERR_INVALID_ARGUMENT,
    ZU_ERR_UNSUPPORTED,     /* codec not compiled in / not registered */
    ZU_ERR_INVALID_DATA,
    ZU_ERR_TRUNCATED,
    ZU_ERR_CHECKSUM,
    ZU_ERR_TRAILING,
    ZU_ERR_MEMORY,
    ZU_ERR_OUTPUT_LIMIT,
    ZU_ERR_RATIO_LIMIT,
    ZU_ERR_INTERNAL
} zu_status;
```

`ZU_OK` is 0; no negative values are ever returned. `zu_status_string()` covers every enumerator (there is a test that asserts this).

**`ZU_ERR_TRUNCATED` means a *wrapper field* arrived short, not "the stream was cut"** -- for the DEFLATE family. *Amended for zstd and lz4-frame (#55):* their decoders parse the whole frame structure, block headers included, and report "valid so far, needs more input" separately from corruption, so for them a frame that ends before it is complete is `ZU_ERR_TRUNCATED` at every position, body included. That is the same rule -- truncation is reported where the decoder can actually see it -- applied to a decoder that can see more. `lz4-block` is the opposite case: a bare block records neither its length nor its end, so a cut can itself be a valid, shorter block, and it never reports `ZU_ERR_TRUNCATED`; a caller that needs truncation detected passes the size (§8). The distinction is not a judgement call, it is a limit of what zukomp can know. zukomp parses the RFC 1950 and RFC 1952 header and trailer itself, so a cut there is recognisably a fixed-size field that did not arrive in full. Inside the DEFLATE body it has only `mz_inflate()`'s answer, and that collapses "needs more input" and "corrupt data" into `MZ_DATA_ERROR` — the same reason §7's checksum distinction requires zukomp to own the zlib wrapper. A body cut short is therefore `ZU_ERR_INVALID_DATA`, and `deflate-raw`, which has no wrapper at all, never reports `ZU_ERR_TRUNCATED` from any truncation position.

Consumers must not read `zukomp_truncated` as "retry with more bytes" or its absence as "the transfer completed": a caller that needs that distinction has it already, from its transport. `test-truncation.R` pins the rule position by position, because it is a rule about what the wrapper can see rather than a policy choice, and could otherwise drift in either direction unnoticed.

R condition hierarchy:

```
error / zukomp_error
├── zukomp_invalid_argument
├── zukomp_unsupported_codec
├── zukomp_undetectable_codec
├── zukomp_invalid_data
├── zukomp_truncated
├── zukomp_checksum_error
├── zukomp_trailing_bytes
├── zukomp_output_limit
├── zukomp_ratio_limit
├── zukomp_memory_error
└── zukomp_internal_error
```

**`ZU_ERR_UNSUPPORTED` from an installed codec is about the stream** (amended 2026-11-23, #138, #150). A well-formed stream that needs something this build lacks is unsupported, not invalid data: a dictionary (zlib's FDICT, a zstd or LZ4 dictionary ID), a window or block past this build's ceiling, and a legacy frame format, zstd v0.1 to v0.7 (magic `0xFD2FB51E`, `0xFD2FB522`..`27`) or LZ4's legacy frame (`0x184C2102`). This build sets `ZSTD_LEGACY_SUPPORT=0`, so libzstd calls a legacy magic `prefix_unknown`; zukomp recognises the magics itself. The R message for these says the stream needs an unsupported feature, and keeps "not available" for a codec that is absent, since the class is the same and the remedies are not.

`zukomp_invalid_argument` is the R-side counterpart of `ZU_ERR_INVALID_ARGUMENT`: a bad argument caught before any C code runs, or narrowed out of range on the way in. It is listed here because it is raised throughout `R/` and was reachable by users long before it was written down.

It also covers a **fractional** `max_output` or `max_ratio`. Both are narrowed to integer types on the way to C, which truncates toward zero, and native `0` means *no limit* — so a limit anywhere in `(0, 1)` disabled the guard it was asked to impose. Rejecting is the only safe answer: these are the decompression-bomb limits, and neither floor nor ceiling can be assumed to be the caller's policy.

Every condition carries `codec`, `input_bytes`, `output_bytes`, and `native_status`. Messages stay one line; the data is for programmatic handling (an HTTP client branches on `zukomp_invalid_data` to implement its deflate fallback, §16).

---

## 8. Public C ABI: types

The header installs to `inst/include/zukomp.h`, compiles standalone as C99 against only `<stddef.h>`/`<stdint.h>`, and mentions neither R nor miniz. R-specific resolution lives in a second header, `zukomp-r.h`.

```c
#define ZUKOMP_ABI_VERSION 1
#define ZU_LEVEL_DEFAULT   INT32_MIN

typedef struct {
    const uint8_t *src;  size_t src_size;  size_t src_pos;
    uint8_t       *dst;  size_t dst_size;  size_t dst_pos;
} zu_buffer;
```

**Cursor semantics, stated so they cannot be misread:** the callee advances `src_pos` and `dst_pos` and never touches the other fields; the caller preserves both across calls and only resets them when it swaps a buffer. The earlier `input_used`/`output_used` shape was ambiguous about whether counts were per-call or cumulative, which is exactly the kind of thing that produces a silent data-corruption bug two packages downstream.

**Without `ZU_DEC_CONCAT_MEMBERS` the stream is the first data frame** (amended 2026-11-23, #137): the first gzip member, or the first zstd or LZ4 frame that is not a skippable one. A skippable frame carries no data, so a decoder steps over it to the next frame exactly as concatenation would and stops after that one; pzstd writes a skippable frame before every data frame, and treating it as the stream decoded such a file to nothing.

**How exact `src_pos` is (decision 29, #79).** A decoder's `src_pos` counts exactly the bytes that belong to the stream, so a caller can resume the next message at the cursor, with one exception. With `ZU_DEC_CONCAT_MEMBERS` set the decoder must decide whether another gzip member or zstd or LZ4 frame follows, and when the bytes after the end begin like that format's magic and the buffer ends before the magic is confirmed or disproved, it consumes them while undecided: the cursor contract lets a caller refill only a spent buffer, so leaving them would spin. If a later buffer disproves the magic, those bytes stay counted. The over-count is at most the magic's length less one (one byte for gzip, three for zstd and lz4-frame), happens only when the magic straddles a buffer boundary, and never changes the outcome: trailing bytes are classified the same at every chunk size. Returning the held prefix instead would need a field `zu_buffer` does not have, which is ABI 2. A caller that needs the exact end decodes without `ZU_DEC_CONCAT_MEMBERS`, where `src_pos` is exact at every chunk size, and continues into a following member itself by resetting the decoder and decoding from the cursor. `test-frames.R` and `test-members.R` pin both halves.

```c
typedef enum {
    ZU_RUN    = 0,   /* consume what you can, buffer the rest */
    ZU_FLUSH  = 1,   /* emit everything buffered so far, stream continues */
    ZU_FINISH = 2    /* no more input follows; terminate the stream */
} zu_flush;
```

`ZU_FLUSH` exists because a boolean `finish` cannot express "put the bytes on the wire now" — needed the moment `zuhttp` compresses a streaming request body. Codecs that cannot flush return `ZU_ERR_UNSUPPORTED` for `ZU_FLUSH`; the capability is advertised in the codec info. A finished flush returns `ZU_NEED_INPUT` for every codec that can flush (#136): the DEFLATE family used to return `ZU_OK`, which `process()` does not return, so a caller flushing until `ZU_NEED_INPUT` never left its loop.

```c
typedef struct {
    uint32_t struct_size;      /* sizeof(zu_encoder_opts) at caller compile time */
    zu_codec codec;
    int32_t  level;            /* ZU_LEVEL_DEFAULT */
    uint32_t flags;
} zu_encoder_opts;

typedef struct {
    uint32_t struct_size;
    zu_codec codec;
    uint64_t max_output;       /* 0 = unlimited */
    uint32_t max_ratio;        /* 0 = unlimited */
    uint32_t flags;            /* ZU_DEC_REJECT_TRAILING, ZU_DEC_CONCAT_MEMBERS,
                                  ZU_DEC_EXPECTED_SIZE */
    uint64_t expected_size;    /* appended (#55); read only with
                                  ZU_DEC_EXPECTED_SIZE */
} zu_decoder_opts;
```

The leading `struct_size` is what lets a v1 consumer keep working when v2 appends fields.

**`expected_size` (#55) is the first appended decoder option, and the decision about where `lz4-block`'s size lands.** An LZ4 block carries no length, so its decoder needs the caller's: Parquet's `LZ4_RAW` page header records it, as Arrow IPC's 8-byte prefix does for every compressed body. Three shapes were considered. A codec-specific option was rejected because it is the "DEFLATE is special" mistake with a different codec's name on it, and because the size is useful to every codec. A new argument to `zu_decompress_one()` was rejected because it changes an existing declaration, which is ABI 2. What landed is an appended field gated by a flag bit, `ZU_DEC_EXPECTED_SIZE`:

- **Gated by a flag, not a sentinel value.** 0 is a real size (an empty payload), and `zu_int_copy_opts()` zero-fills whatever a struct compiled against an older header lacks, so "0 means unknown" would have made every old consumer claim an empty payload. A flag an old consumer never sets is unambiguous. Setting the flag with a `struct_size` that does not cover the field is `ZU_ERR_INVALID_ARGUMENT`, not a silent "expected 0".
- **Enforced by the core for every codec, like `max_output`.** `zu_decoder_process()` shrinks the codec's window to the tighter of `max_output` and the expected size, so a codec physically cannot write past it; output beyond it, or a stream that ends short of it, is `ZU_ERR_INVALID_DATA`. When `max_output` is the tighter, it binds and crossing it is `ZU_ERR_OUTPUT_LIMIT` as before. The size never relaxes `max_output`.
- **Advisory to the codec only where the codec needs it.** `lz4-block` decodes in one pass into exactly that many bytes, directly into the caller's window when it fits. Without the flag it has to search for the size (§20); every other codec ignores the field, since the core already enforces it.

`ZUKOMP_ABI_VERSION` stays 1: no existing declaration changed meaning, and `ZU_DECODER_OPTS_REQUIRED_SIZE` is unchanged. The earlier draft applied this trick to the API table but passed `int level` as a bare argument — which would have forced an ABI break at the first codec with a differently-shaped parameter.

```c
typedef struct {
    uint32_t    struct_size;
    zu_codec    codec;
    const char *name;
    const char *content_encoding;   /* NULL if not an HTTP content-coding */
    const char *source;             /* package that registered it */
    int32_t     level_min, level_max, level_default;
    uint32_t    flags;              /* ZU_CAN_ENCODE | ZU_CAN_DECODE | ZU_CAN_FLUSH */
    int         detectable;
    int32_t     level_fast, level_best;  /* appended after v1; read only when
                                            struct_size covers them (§4) */
} zu_codec_info;
```

`zu_codec_info` is the read-only projection of a codec's vtable (§10) and the C-level source of everything `komp_codecs()` reports.

Opaque handles are `zu_encoder` / `zu_decoder`. Not `inflater`/`deflater`: that is DEFLATE vocabulary in a codec-neutral header.

---

## 9. Public C ABI: functions

```c
/* discovery ------------------------------------------------------- */
zu_codec    zu_codec_lookup(const char *name);
zu_codec    zu_codec_from_content_encoding(const char *token);
int         zu_codec_available(zu_codec codec);
zu_status   zu_codec_get_info(zu_codec codec, zu_codec_info *out);
zu_status   zu_codec_list(zu_codec *out, size_t cap, size_t *n_out);
zu_status   zu_sniff(const uint8_t *buf, size_t n, zu_codec *out);

/* streaming ------------------------------------------------------- */
zu_status   zu_encoder_new(zu_encoder **out, const zu_encoder_opts *opts);
zu_status   zu_encoder_process(zu_encoder *e, zu_buffer *buf, zu_flush flush);
zu_status   zu_encoder_reset(zu_encoder *e, const zu_encoder_opts *opts);
void        zu_encoder_free(zu_encoder *e);

zu_status   zu_decoder_new(zu_decoder **out, const zu_decoder_opts *opts);
zu_status   zu_decoder_process(zu_decoder *d, zu_buffer *buf, zu_flush flush);
zu_status   zu_decoder_reset(zu_decoder *d, const zu_decoder_opts *opts);
void        zu_decoder_free(zu_decoder *d);

/* one-shot -------------------------------------------------------- */
zu_status   zu_compress_bound(zu_codec c, int32_t level, size_t n, size_t *out);
zu_status   zu_compress_one(const zu_encoder_opts *opts,
                            const uint8_t *src, size_t n,
                            uint8_t *dst, size_t cap, size_t *written);
zu_status   zu_decompress_one(const zu_decoder_opts *opts,
                              const uint8_t *src, size_t n,
                              uint8_t *dst, size_t cap, size_t *written);

/* misc ------------------------------------------------------------ */
const char *zu_status_string(zu_status s);
uint32_t    zu_abi_version(void);
zu_status   zu_register_codec(const zu_codec_vtable *v);   /* experimental, §10 */
```

Three additions over the previous draft, each with a concrete caller:

- **`zu_*_reset()`** — a keep-alive HTTP client should allocate one decoder per connection, not one per response. Without reset, the stated goal of low allocation overhead is unreachable through this API. A reset re-parameterises the stream it is given: an explicit `level` must take effect on the *payload*, not only on whatever the wrapper advertises, and `ZU_LEVEL_DEFAULT` means "keep this stream's level", not "revert to the codec's". Per-stream counters (`total_in`/`total_out`, and so every limit budget) start again.
- **`zu_compress_bound()` and the one-shot pair** — `zuhttp` should not have to drive a streaming loop to gzip a 200-byte request body.
- **`zu_codec_available()` / `zu_codec_list()`** — the runtime capability query. This is what makes "add Brotli later" a non-event: new enum value, new vtable, **no ABI bump**, and downstream code that already asks what is available picks it up for free.

Every function returns `zu_status`. (The earlier draft had `zu_inflater_new` returning bare `int` while its sibling returned `zu_status`.)

### The handle lifecycle (decision 28, #71)

An encoder or decoder outlives the call that made it: a consumer holds one across calls and resets it per message. What it does out of order is specified here, and the **core** enforces it in `src/zu_stream.c`, so every codec, a third-party one included, gives the same answers. A codec's own library is never asked.

1. **A failure is sticky.** Once `process()` returns an error that the stream produced -- from the codec, from a core limit (`ZU_ERR_OUTPUT_LIMIT`, `ZU_ERR_RATIO_LIMIT`), from the expected size, or `ZU_ERR_TRAILING` -- every later `process()` on that handle returns that same status, consumes no input and writes no output, until a successful reset. This holds whatever the later call passes, a NULL buffer included. Output the failing call itself wrote is not a valid prefix of anything; the caller discards the stream.
2. **A refused call changes nothing.** A call the core rejects before the stream sees it -- a NULL or inconsistent buffer, an unknown flush value, `ZU_FLUSH` on a codec without `ZU_CAN_FLUSH` (`ZU_ERR_UNSUPPORTED`), `ZU_RUN` or `ZU_FLUSH` after a call that passed `ZU_FINISH`, input to an encoder that has ended -- returns its error and is not recorded: the stream carries on as if it had not been made. This is zlib's split between `Z_STREAM_ERROR` and `Z_DATA_ERROR`, and the reason for it is the same: a caller probing whether a codec can flush must not lose the stream by asking.
3. **`ZU_FINISH` is final.** It says no more input follows (§8), so once a call has passed it, every later call must pass it too, presenting whatever input the earlier call left unconsumed. Left to the codecs, a later `ZU_RUN` was miniz's "invalid data", liblz4 closing the frame and dropping the new input, and libzstd quietly reopening it.
4. **The end is stable.** After `ZU_STREAM_END`, a call with no input returns `ZU_STREAM_END` again, however often. Input to an ended encoder is refused (rule 2). Input to an ended decoder is not consumed: it is `ZU_ERR_TRAILING`, and a failure under rule 1, when `ZU_DEC_REJECT_TRAILING` is set, and `ZU_STREAM_END` otherwise -- so whether trailing bytes fail the stream does not depend on whether they shared a buffer with its end.
5. **A zero-length call moves no input, and a decoder's `ZU_NEED_INPUT` means nothing is owed.** A decoder answers `ZU_NEED_INPUT` only when it holds no decoded output it has not delivered; while it holds some, the answer is `ZU_NEED_OUTPUT`, with or without input left to offer, so a zero-length call with output room delivers what is owed and a caller that waits for input on `ZU_NEED_INPUT` never waits on output. A decoder can hold a great deal after taking all it was offered -- miniz up to its 32 KiB dictionary, libzstd and liblz4 their internal buffers -- so when it is stalled with no input and no room, the codec asks its library for one byte (`zu_int_frames_stalled()`, and the stall probe in `codec_deflate.c`) instead of guessing; the byte is owed to the next window. Answering `ZU_NEED_INPUT` for every such stall, after #64, left a streaming caller waiting on the network with output owed. An encoder under `ZU_RUN` may hold compressed bytes back -- that is what `ZU_FLUSH` is for -- and may write its header, which is output, not progress through the input.
6. **Reset returns any handle to a fresh stream** -- failed, ended or mid-stream -- and restarts the limit budget. A reset the core refuses (a different codec, an invalid level, a short `struct_size`) changes nothing. A reset the *codec* fails leaves its state unknown, so the handle fails with that status until a later reset succeeds.
7. **Free is always safe**: in every state, and on NULL.

The alternatives were the status quo -- whatever each codec's library did, which the assurance pass measured as three different behaviours (miniz repeated its error; libzstd and liblz4 returned a different one per call and then decoded fresh input as if nothing had happened; and after a failure the core itself raised, every codec answered `ZU_STREAM_END`, #83) -- and a contract enforced per codec, which a third-party codec could break. Nothing in the ABI changed: the same functions, types and enum values, with behaviour that was unspecified now specified. `tests/testthat/test-lifecycle.R` asserts every rule for every codec through `zu_test_sequence()`, and `fuzz/fuzz_lifecycle.c` checks fuzzed operation sequences against a model of it.

---

## 10. The codec vtable

> **Experimental in ABI 1 (decided for 0.1.0, §22 decision 17).** `zu_codec_vtable` and `zu_register_codec()` ship, but outside the stability promise that covers the rest of the ABI. No satellite codec exists, so the registration surface has only ever met `tools/zukomptest`, and its field set may change when a real one arrives — in a minor release, without an ABI bump. Everything this section says about **limits** is not experimental: a registered codec cannot bypass `max_output`, and `tools/zukomptest` keeps proving it.

```c
typedef struct {
    uint32_t     struct_size;
    uint32_t     codec;              /* zu_codec, or >= ZU_CODEC_VENDOR_BASE */
    const char  *name;
    const char  *content_encoding;   /* NULL if not an HTTP content-coding */
    const char  *source;             /* registering package name */

    int32_t      level_min, level_max, level_default;
    uint32_t     flags;              /* ZU_CAN_ENCODE | ZU_CAN_DECODE | ZU_CAN_FLUSH */

    const uint8_t *magic;            /* NULL if not sniffable by constant */
    size_t         magic_len;
    size_t         magic_offset;
    int          (*sniff)(const uint8_t *buf, size_t n);  /* optional predicate */

    zu_status (*encoder_new)(void **st, const zu_encoder_opts *opts);
    zu_status (*encoder_process)(void *st, zu_buffer *buf, zu_flush flush);
    zu_status (*encoder_reset)(void *st, const zu_encoder_opts *opts);
    void      (*encoder_free)(void *st);

    zu_status (*decoder_new)(void **st, const zu_decoder_opts *opts);
    zu_status (*decoder_process)(void *st, zu_buffer *buf, zu_flush flush);
    zu_status (*decoder_reset)(void *st, const zu_decoder_opts *opts);
    void      (*decoder_free)(void *st);

    zu_status (*bound)(int32_t level, size_t n, size_t *out);

    /* optional, appended after v1; the core requires only the prefix
       through `bound` (ZU_VTABLE_REQUIRED_SIZE), see §4 */
    int32_t      level_fast, level_best;
} zu_codec_vtable;
```

**Limits are not in the vtable.** `max_output` and `max_ratio` are enforced by the core stream driver, which sees every byte through the cursor. A codec implementation cannot forget to enforce them, cannot enforce them inconsistently, and a third-party codec inherits the protection automatically. This is the single most important reason the registry sits above the codecs rather than beside them.

`zu_register_codec()` is **not thread-safe** and may only be called during package initialization (`R_init_*`), before any encoder or decoder exists. Registering a codec id twice is `ZU_ERR_INVALID_ARGUMENT`.

**Identity invariants.** The registry is process-global, append-only and has no removal API, so one malformed satellite poisons codec discovery for the entire session. Uniqueness of the numeric id is therefore not enough — *name* is the key every R-level lookup uses. `zu_register_codec()` returns `ZU_ERR_INVALID_ARGUMENT` unless all of the following hold:

- a **declared** codec id carries exactly that declaration's canonical name;
- an **undeclared** id is at or above `ZU_CODEC_VENDOR_BASE` (values in the reserved gap below it are identities zukomp may declare later, and accepting one now would let a future release silently reinterpret an existing registration);
- the name matches no declared codec's name, *including a declared codec whose implementation is absent* — an unavailable row such as `zstd` is precisely a name reserved for a satellite to claim **with the declared id**, not for an unrelated vendor codec to squat;
- the name duplicates no already-registered name;
- the `content_encoding` token, case-insensitively, duplicates neither a declared nor a registered one, since content-coding lookup is first-match-wins.

Without these, a vendor id could register the name `"gzip"`: `komp_codecs()` then had two rows with that id, R's scalar `if (!row$available)` received a length-two logical and errored, and every ordinary operation naming gzip was unusable for the rest of the session — while native lookup still preferred the built-in, so C and R resolved the same name differently.

**Known deviation: the member probe's consumed count.** When gzip's next-member probe holds a `0x1F` that a *later buffer* disproves, that byte has already been counted as consumed and cannot be given back — `src_pos` belongs to a call that has returned. It applies only when the two magic bytes land in different buffers; a lone trailing `0x1F` is exact, since `ZU_FINISH` now arrives with the final bytes and the probe can see it is the last one. The trailing-bytes *classification* is identical at every chunk size, and the count is not reachable from the R API, but a C consumer resuming a connection from the cursor sees it one byte late. Pinned in `test-members.R`. Closing it needs a pushback in the core. *Amended 2026-11-10 (#79):* zstd and lz4-frame have the same deviation with a four-byte magic, up to three bytes; decision 29 makes it the one documented exception to an exact cursor (§8), with decoding without `ZU_DEC_CONCAT_MEMBERS` as the exact alternative.

**Registry mutation is observable.** `zu_int_registry_generation()` counts successful registrations, and the R-side `komp_codecs()` cache keys on it. It must not key on the table's shape: a satellite implementing a *declared* codec changes a row's `available` without changing the row count, so a shape-derived key never invalidates for exactly the case satellites exist to serve.

---

## 11. Vendoring and package split

> **Amended 2026-10-21 (#55): zstd and LZ4 are in the core.** The split below was decided on three grounds, and re-examined they did not hold for these two. *Size:* qio 0.1.1 ships the same zstd 1.5.7 tree and lz4 1.10.0 in a 1.15 MB CRAN tarball, far below the ~5 MB line. *Licences:* zstd is BSD-3 (offered dual with GPLv2; zukomp takes BSD-3 only) and the lz4 library is BSD-2, both recorded in `inst/COPYRIGHTS` and `LICENSE.note` and installed under `licenses/`. *C++:* that argument was about Snappy; zstd and LZ4 are C, like miniz. As this section always said, the split "is a shipping decision, not an architectural one": the ids (17, 18, 19) and the vtable shape are exactly those reserved, and nothing in the header changed to accommodate them beyond the appended `expected_size` (§8). The cost accepted is release coupling -- a zstd fix is now a zukomp release, and every `LinkingTo` consumer rebuilds its fixture -- the same trade the family made for miniz. Brotli and Snappy keep the satellite plan below; ROADMAP stages 22 and 23 are withdrawn.

> **Amended 2026-12-02 (#173, decision 35): Snappy is in the core too.** The one argument that kept it a satellite was "Snappy upstream is C++", and a maintained C implementation exists: carquet's `src/compression/snappy.c` (Google's format, raw block encode and decode, MIT repository licence over Google's BSD-style notice), which qio already ships. `snappy-raw` (21) and `snappy-frame` (20) take their reserved ids; the framing format, with its masked CRC-32C, is zukomp's own code (`src/codec_snappy.c`), since carquet implements only the raw block. Vendored as `src/vendor/snappy/` from carquet v0.9.0, with two local patches (no stdio; little-endian loads and stores, which the format requires and upstream left native-endian). The NEON and SSE2/SSSE3 paths are guarded by the compiler's own feature macros with a scalar fallback. Brotli alone keeps the satellite plan.
>
> Vendored as `src/vendor/zstd/` (upstream `lib/common`, `lib/compress`, `lib/decompress` and the two public headers; not `dictBuilder/`, `legacy/`, `deprecated/` or the x86-64 assembly) and `src/vendor/lz4/` (`lz4.c`, `lz4frame.c`, `lz4hc.c`, `xxhash.c` and headers: the frame API needs the HC compressor for levels 2 and up and xxHash for its checksums, so the block API alone that qio ships is not enough). Both are pinned by tag, commit and archive sha256 in `tools/vendor/manifest.tsv`, fetched by `tools/vendor/fetch` and verified by `tools/vendor/verify` exactly as miniz is. Each carries one local patch removing a `#pragma ... diagnostic ignored`, which R CMD check reports and which suppresses nothing that can fire in this build.
Vendoring five upstreams is a different problem from vendoring one, and the differences are not cosmetic:

- **Snappy upstream is C++**, which conflicts with a pure-C core.
- **Licenses differ**: miniz MIT; Brotli MIT; zstd BSD-3 **dual-licensed GPLv2**; LZ4 BSD-2 for the library, GPLv2 for the programs; Snappy BSD-3. `License:` and `LICENSE.note` must be accurate per vendored source.
- **Source size**: CRAN starts objecting past roughly 5 MB of source tarball, and zstd alone is substantial.

**Decision: core + satellites.**

```
zukomp                 registry, stream driver, limits, errors,
                       identity + deflate-raw + zlib + gzip (miniz)
                       target: < 1 MB of vendored source

zukomp.brotli          LinkingTo: zukomp, Imports: zukomp
zukomp.zstd            each registers its codec in R_init_*
zukomp.lz4             via zu_register_codec()
zukomp.snappy          (may be C++ — the core stays C)
```

Satellites are `Suggests:` of `zukomp`. When `komp_compress(x, "zstd")` finds the codec unregistered, `zukomp` attempts `loadNamespace("zukomp.zstd")`; if that fails it raises `zukomp_unsupported_codec` naming the package to install. Nothing in the core knows what a satellite contains.

*Not implemented in 0.1.0.* Nothing in `R/` calls `loadNamespace()`, and the error for a declared-but-unregistered codec says no implementation has been released — until 0.1.0 it said the codec "ships in a separate package", which named none because none exists. Auto-loading waits for the first satellite. The reserved rows stay in `komp_codecs()` meanwhile (§22 decision 17, [#33](https://github.com/pedrobtz/zukomp/issues/33)).

This also disposes of the Snappy C++ problem: C++ is confined to one satellite and never reaches the core or `zuhttp`.

The split is a *shipping* decision, not an architectural one. If a codec turns out small enough to fold into the core later, the codec id and vtable are unchanged.

### Update process

Replace the single-purpose `tools/update-miniz` with a manifest-driven `tools/vendor/`:

```
tools/vendor/manifest.tsv   # source, repo, tag, commit, sha256, license, defines, patches
tools/vendor/fetch          # fetch + verify sha256 + extract + record
tools/vendor/verify         # re-verify the tree against the manifest
tools/patches/<source>/     # explicit, reproducible, ideally empty
```

CI rejects any diff under `src/vendor/` that does not update `manifest.tsv`.

---

## 12. Build configuration

`src/Makevars` stays minimal, sets no optimization flags (CRAN forbids), and declares no `SystemRequirements`.

```make
PKG_CPPFLAGS = -I. -Ivendor/miniz \
  -DMINIZ_NO_ARCHIVE_APIS \
  -DMINIZ_NO_ARCHIVE_WRITING_APIS \
  -DMINIZ_NO_STDIO \
  -DMINIZ_NO_TIME \
  -DMINIZ_NO_ZLIB_COMPATIBLE_NAMES \
  -DMINIZ_NO_PNG_APIS \
  -DMINIZ_NO_ASSERT
```

Seven defines. The last two take effect only because of local patches (`0001` and `0003`, below).

*Since #208 (decision 37)* these seven are the codecs' view of `miniz.h`, not the miniz `zukomp.so` links. `archive_*()` needs the ZIP reader and writer in the shared object, so it links `vendor/miniz/miniz_zip.o`, the compilation `libzukomp.a` carries (`MINIZ_ZIP_CPPFLAGS` in `src/Makevars`). That compilation turns the archive, writing, stdio and time defines off and adds `MINIZ_NO_CLOCK`; `MINIZ_NO_ZLIB_COMPATIBLE_NAMES`, `MINIZ_NO_PNG_APIS` and `MINIZ_NO_ASSERT` hold for every object. The trimmed `miniz.o` is no longer built. The global set stays because `fuzz/build.sh` reads it, and the four entries the ZIP layer undoes only remove declarations the codecs never use. `komp_info()$build_flags` reports the linked miniz's set.

`MINIZ_NO_ZLIB_COMPATIBLE_NAMES` is not optional. **Corrected against miniz 3.1.2 at vendoring time:** the zlib-compatible names are no longer `#define`s onto `mz_*` (as miniz 2.x had them) but `static MZ_FORCEINLINE` *functions* named `compress`, `uncompress`, `deflate`, `inflate`, `crc32`, `adler32` and friends, plus `#define`s for `ZLIB_VERSION`, `MAX_WBITS` and `MAX_MEM_LEVEL`. The conclusion is unchanged and if anything stronger: without the flag, every translation unit that includes `miniz.h` acquires file-scope definitions that collide with the zlib R itself links, and the macros leak regardless. The flag stays mandatory; only the mechanism it defuses has changed.

**`MINIZ_NO_PNG_APIS` is ours, not upstream's.** miniz places `tdefl_write_image_to_png_file_in_memory{,_ex}` in the *deflate* section, guarded only by `MINIZ_NO_DEFLATE_APIS` — which zukomp needs. The archive defines therefore do not remove the PNG writer, and it was verified to survive them (`nm` on the built object). Since §24 criterion 14 requires no PNG symbol to be reachable, `tools/patches/miniz/0001-guard-png-writer.patch` adds an opt-out `#ifndef MINIZ_NO_PNG_APIS` guard, written to be upstreamable unchanged. This is one of seven patches the vendored miniz carries (`0001`–`0007`; `0004` is §22 decision 21, `0005` decision 27, `0006` refuses the reserved literal/length symbols 286 and 287, #94, and `0007` is decision 34's `MINIZ_NO_CLOCK`, which only the archive's compilation defines).

**`0002-validate-match-distance.patch` is also ours.** `tinfl` rejected an out-of-range match distance only under `TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF`, because the test it used — `dist > dist_from_out_buf_start` — is only meaningful there: on a wrapping output buffer that offset returns to 0 every 32 KiB, so it records position in the window rather than how much of the window was ever written. `mz_inflate()` sets that flag only for an `MZ_FINISH` on the first call, and §13's own reasoning makes `codec_deflate.c` rewrite a first-call `MZ_FINISH` to `MZ_SYNC_FLUSH` so a too-small output buffer is not misreported as corrupt input — so zukomp took the unchecked path always. A stream claiming a distance past the bytes it had emitted, or a reserved distance code 30/31, therefore read into the dictionary `mz_inflateInit2()` obtains from `malloc` and never clears, and its contents were returned as decompressed data. RFC 1951 §3.2.5 requires rejection, and §24 criterion 5's "never reports success" is violated by returning bytes. The patch tracks bytes emitted since `tinfl_init()` and bounds the distance by `min(that, window)` — what zlib does with `state->whave`. miniz exposes no preset-dictionary API, so history cannot arise any other way and no valid stream is rejected; `test-malformed.R` asserts both directions, the rejection *and* the absence of false rejections past the window edge.

`assert()` is a related hazard rather than a define: miniz's `MZ_ASSERT` expands to `assert`, and miniz calls it on paths reachable from malformed input. R's own `R_XTRA_CPPFLAGS` supplies `-DNDEBUG`, so ordinary and CRAN builds compile it away; a build with `-UNDEBUG` (which `devtools`' debug install uses) does not, and could abort the R session rather than raise a condition. Hardening this belongs to Stage 13 alongside the rest of the abort-path audit. *Done after v1:* `tools/patches/miniz/0003-guard-mz-assert.patch` wraps `MZ_ASSERT`'s definition in `#ifndef` and adds `MINIZ_NO_ASSERT`, which `src/Makevars` sets.

zstd and lz4 add their own (§11): `XXH_NAMESPACE=ZSTD_` globally and `XXH_NAMESPACE=LZ4_` for lz4's four objects through per-object rules, because each library bundles its own xxHash and both link into one shared object; `ZSTD_DISABLE_ASM=1` and `ZSTD_LEGACY_SUPPORT=0`, matching what is vendored; `ZSTDLIB_VISIBLE=`, `ZSTDERRORLIB_VISIBLE=`, `LZ4LIB_VISIBILITY=` and `LZ4FLIB_VISIBILITY=` empty, because both libraries mark their public functions `visibility("default")` explicitly and would otherwise be re-exported from `zukomp.so` despite `$(C_VISIBILITY)` (§14); and `NDEBUG` restated last on lz4's objects, because lz4's `xxhash.c` asserts unconditionally and a `-UNDEBUG` debug build would otherwise link `abort()`, the same hazard `MINIZ_NO_ASSERT` closes for miniz. `test-abi.R` asserts the export set is still `R_init_zukomp` alone, that each xxHash carries its prefix, and that no `abort`, `exit`, stdio or system-RNG symbol is linked.

Exact defines are re-verified on every vendored update; the manifest records the set that was validated, and `tools/vendor/verify` fails if `src/Makevars` and the manifest drift apart in either direction. It applies the same both-directions rule to the patch set, across the manifest, `tools/patches/` and `inst/COPYRIGHTS` — the last because a patch to third-party source carries a disclosure obligation, and an attribution nothing compares against goes stale without anything failing.

Language level: C99 for project code. No C11 atomics, no compiler intrinsics, no architecture-specific assembly, no non-portable thread APIs. Vendored sources may use whatever dialect upstream requires.

---

## 13. Memory, longjmp safety, and interrupts

The previous draft covered ownership but not R's non-local exit, which is the most likely source of real bugs in a package like this.

**Ownership.** The caller owns input and output buffers. `zukomp` owns stream state only. `zu_*_process()` performs no output allocation. Whole-buffer R functions grow their own output buffer using `zu_grow()` with checked `zu_add()`/`zu_mul()`; never a bare `size *= 2`.

**Rules for the R glue, which are binding:**

1. **No `Rf_error()` from inside the codec loop.** The C layer returns `zu_status`; only the outermost `.Call` entry point raises. Anything else leaks whatever the loop had allocated, because `Rf_error()` longjmps past `free()`.
2. **Growing output buffers use `R_alloc`** with `vmaxget`/`vmaxset`, so the R error path reclaims them, or are owned by an external pointer with a registered finalizer.
3. **Stream state crossing a `.Call` boundary lives in an external pointer** with `R_RegisterCFinalizerEx(ptr, fin, TRUE)`. This is the only safe way to expose R-level streams in phase 2, and building the invariant now costs nothing. The owner comes first: create the external pointer empty, register its finalizer, and only then create the native object and `R_SetExternalPtrAddr()` it. Both of the first two steps can longjmp, and the drive loop once created its stream handle before them, so a jump there leaked it (#78). The same applies to `R_alloc`: a harness that holds a handle in a bare local allocates from R before creating it, never after. `zu_test_stream_live()` counts the drive loop's handles, because the gc-drift tests see an external pointer and never the malloc'd handle behind it.
4. **`R_CheckUserInterrupt()` is called in the whole-buffer loop** — decompressing a gigabyte must be interruptible — and it longjmps, so it is subject to rules 1–3.

**Allocation of codec state.** Started on the vendored codec's own allocation path. Note that miniz's `tdefl_compressor` is a few hundred KB; storing it inline in the opaque handle is a real memory decision, not a free optimization, and is deferred until benchmarks justify it. No custom allocator callbacks in v1.

---

## 14. Symbol namespacing

| layer | prefix | rationale |
|---|---|---|
| R exports | `komp_` | distinctive across an attached `zu*` family |
| C ABI | `zu_` | short; reserved for zukomp across the `zu*` family (below) |
| registration / entry points | `zukomp_` | `R_init_zukomp`, `zukomp_api_v1`, `zukomp_get_api` |
| internal only | `zu_int_` | never installed |

The `zud_*` / `ZUD_*` spellings from the previous draft are retired. Include guard is `ZUKOMP_H`.

**`zu_` / `ZU_` is zukomp's public C namespace, family-wide.** A header does not namespace anything in C: every translation unit that includes `zukomp.h` sees every `zu_` typedef, enumerator and macro in it. So no sibling may use the prefix, internally or publicly — each takes its own, as `zuxml` (`zux_`) and `zucrypt` (`zuc_`) already do. The rule is not hypothetical. `zuhttp`'s internal C core defines its own `zu_buffer` typedef and `ZU_OK` enumerator, and a translation unit including both its headers and `zukomp.h` fails to compile (`redeclaration of enumerator 'ZU_OK'`, `conflicting types for 'zu_buffer'`). `zuhttp` moves its internal prefix off `zu_` ([pedrobtz/zuhttp#15](https://github.com/pedrobtz/zuhttp/issues/15)), and zukomp keeps it: its prefix is part of an ABI that downstream code compiles against, whereas an internal prefix has no consumer. Recorded as decision 16 in §22.

Never exported under any circumstances: `deflate`, `inflate`, `compress`, `uncompress`, `deflateInit`, `inflateInit`, `crc32`, `adler32`, or anything else that reads as the zlib ABI.

**`zukomp.so` exports `R_init_zukomp` and nothing else** *(added for 0.1.0, #34)*. `src/Makevars` compiles with `PKG_CFLAGS = $(C_VISIBILITY)`. Nothing is lost by it: `.Call` entry points are reached through `R_registerRoutines` and the C ABI through `R_RegisterCCallable`, so no consumer ever needed a symbol, and an exported miniz could only bind to another package's vendored copy in the same process. The flag reaches `libzukomp.a` as well, deliberately: a hidden symbol in a static archive still resolves within the link that pulls it in, so a consumer calls `mz_zip_*` as before but no longer re-exports miniz from its own shared object. Windows is outside this: R exports from a `.def` file there and `$(C_VISIBILITY)` is empty. The consequence for testing is that "is not exported" stopped meaning "is not compiled in", so every trim audit in `test-abi.R` reads the object's full symbol table, and refuses to answer unless it can see `tinfl_decompress` there.

**In `libzukomp.a`, the vendored codec libraries are renamed to `zukompv_`** *(#173, decision 36)*. Hidden visibility keeps the archive's symbols out of a consumer's export table, but not out of the consumer's own link, and the archive is linked into shared objects that may carry another zstd, lz4 or snappy (qio vendors all three). So every external symbol of the archive's zstd, lz4 (both xxHash copies included) and snappy compilation is `zukompv_<name>`, by a generated rename header (`src/archive/zu_archive_names.h`, `tools/make-archive-names.sh`) that every archive translation unit includes first. `zukomp.so` is not renamed: nothing links against it. miniz keeps `mz_`, `tdefl_` and `tinfl_`: its header is installed and consumers (zuxlsx, zuarchive) call it, and assert on it, by name. zukomp's own symbols keep `zu_`, which this section already reserves family-wide. `test-linking.R` fails on any other global name the archive defines.

**So a consumer of `libzukomp.a` gets the archive's miniz, and must not link a second one** *(recorded 2026-12-23, #187, decision 36)*. Because miniz keeps its names, the archive's `codec_deflate.o` and `zu_gzip.o` reach miniz by `mz_inflate`, `tinfl_decompress` and the rest, and a linker resolves each name to the first definition it meets. A consumer that links its own miniz, as an object or a library ahead of the archive, therefore supplies those names, the archive's miniz object is never pulled in, and nothing fails to link: the archive's deflate-raw, zlib and gzip run the consumer's copy. They lose patches 0002 (match distance on the wrapping path), 0004 (missing end-of-block) and 0006 (reserved codes), the byte-for-byte equivalence with `zukomp_api()`, and, if the two miniz versions differ, any agreement on `tinfl_decompressor`'s layout, which patch 0002 changes. The review of #181 reproduced it on macOS's linker: a fixed-Huffman block using the reserved symbol 286 was refused by the archive alone and decoded, as `A`, beside upstream tinfl. The restriction is documented in `zukomp.h` above `zukomp_static_api()` and in the README, and `tools/zukomplink`'s `test-static-table.R` ("the archive's DEFLATE codecs run the archive's patched miniz") decodes every vector of the malformed DEFLATE corpus through the static table, so a consumer bound to another miniz fails there: with the patches reversed in a second miniz linked into the fixture, 8 of the corpus's 16 refusals were accepted, one-shot and split, and the block with no end-of-block code ran to `max_output` when split (17 failed expectations), while every other static-table test passed. Giving the codec path's miniz archive-private names would lift the restriction; it would change decision 36 and is not done.

---

## 15. Downstream linkage

`LinkingTo:` supplies headers only; it does not link object code across installed packages. The ABI is therefore delivered through R's registered C-callable mechanism, with a single versioned table so downstream does one lookup instead of one per function.

```c
typedef struct {
    uint32_t abi_version;
    uint32_t struct_size;

    zu_codec  (*codec_lookup)(const char *);
    int       (*codec_available)(zu_codec);
    zu_status (*codec_get_info)(zu_codec, zu_codec_info *);
    zu_status (*sniff)(const uint8_t *, size_t, zu_codec *);

    zu_status (*encoder_new)(zu_encoder **, const zu_encoder_opts *);
    zu_status (*encoder_process)(zu_encoder *, zu_buffer *, zu_flush);
    zu_status (*encoder_reset)(zu_encoder *, const zu_encoder_opts *);
    void      (*encoder_free)(zu_encoder *);

    /* decoder quartet, one-shot pair, status_string, register_codec ... */
} zukomp_api_v1;
```

**The table's type lives in `zukomp.h`; resolving it lives in `zukomp-r.h`** (#132). The `typedef` is R-free -- every field is a `zu_*` type -- so it sits at the end of `zukomp.h`, and code that is only handed the pointer needs that header alone: a reader's static archive (qio, zuarrow, zucsv), its C tests and its fuzzers name `zukomp_api_v1` and call through it with no R include path. Getting the pointer is R API, `zukomp_api()` in `zukomp-r.h`, on R's main thread (§19); `zukomp-r.h` includes `zukomp.h`, so a consumer that includes only `zukomp-r.h` sees the same type as before. Moving it changed no field, no order and no `ZUKOMP_ABI_VERSION`. `tools/ci/header-probes.sh` compiles a translation unit that includes only `zukomp.h`, with no R headers on the include path, and names the type.

`abi_version` + `struct_size` answer different questions. The version changes only when an existing declaration changes meaning -- a break -- and `zukomp_get_api()` serves only the exact version asked for. Appending a table entry or an options field bumps nothing: `struct_size` grows, an older consumer reads the fields it knows, and `zukomp-r.h`'s resolver refuses a table smaller than the struct it was compiled against, which is a zukomp older than the consumer's header (decision 32). Adding a codec appends nothing — it is a new enum value discovered through `codec_available()`.

```c
void attribute_visible R_init_zukomp(DllInfo *dll) {
    R_registerRoutines(dll, NULL, callMethods, NULL, NULL);
    R_useDynamicSymbols(dll, FALSE);
    R_forceSymbols(dll, TRUE);
    R_RegisterCCallable("zukomp", "zukomp_get_api", (DL_FUNC) zukomp_get_api);
    /* the archive layer's table, under zukomp's name since #208 */
    R_RegisterCCallable("zukomp", "zuarchive_get_api",
                        (DL_FUNC) zuarchive_get_api);
}
```

### The consumer-side gotcha, stated explicitly

`Imports: zukomp` in `DESCRIPTION` does **not** load zukomp's namespace unless the consumer's `NAMESPACE` contains an actual `import()`/`importFrom()` directive. Without it, `R_GetCCallable("zukomp", ...)` called from `R_init_zuhttp` can fail because zukomp's DLL is not loaded yet.

> **Measured at Stage 12, and this claim did not hold.** `tools/zukomptest` registers its codec from `R_init_zukomptest`, which resolves the API table via `R_GetCCallable`. Removing the `importFrom()` from its `NAMESPACE` and reinstalling did **not** break registration on R 4.5.2: a package listed in `Imports:` has its namespace — and therefore its DLL — loaded first regardless. The `importFrom()` is still required of consumers (§16) and still recommended by *Writing R Extensions*, because leaning on the `DESCRIPTION` field alone is undocumented behaviour, but it is not the load-bearing thing this section claimed. The lazy resolver below is worth keeping on its own merits; it simply is not what rescues this case.

**Therefore the header helper resolves lazily and caches**, rather than resolving at DLL init:

```c
static const zukomp_api_v1 *zukomp_api(void) {
    static const zukomp_api_v1 *cached = NULL;
    if (cached == NULL) {
        const zukomp_api_v1 *(*get)(uint32_t) =
            (const zukomp_api_v1 *(*)(uint32_t))
                R_GetCCallable("zukomp", "zukomp_get_api");
        cached = get(ZUKOMP_ABI_VERSION);
    }
    return cached;
}
```

`zukomp_get_api()` takes the ABI version the consumer was compiled against and returns `NULL` if it cannot satisfy it, so a version mismatch is a clean error rather than a wild call.

~~Rejected alternative for the **codec** surface: shipping it as `inst/lib/libzukomp.a`.~~ *Reversed 2026-12-02 (#173, decision 36).* It was rejected because it duplicates codec code into every consumer's `.so` and a security fix then reaches a consumer only when the consumer is rebuilt. Both costs are real and are now accepted for one class of consumer: a reader whose decoding runs with no R at all (zugodb's readers, qio's Parquet pages, zuarrow's IPC bodies), for which the table route would mean a run-time dependency on the loaded R package. The table stays the route for everything else, and a package may use both. See *Two consumption modes* below.

### Two consumption modes

An archive *is* shipped. `libzukomp.a` — built in `src/` and installed to `<pkg>/lib${R_ARCH}/` by `src/install.libs.R`, not kept under `inst/` — holds a second compilation of `miniz.c` with the ZIP reader and, since #174, the ZIP writer enabled (`src/Makevars`), and since #173 a second compilation of zukomp's core and every built-in codec, reached through `zukomp_static_api()` (below). Since #208 it also holds the archive layer's objects (`src/zuar/`), the same objects `zukomp.so` links. No R glue: no `init.c`, `zu_whole.c`, `zukomp_r.c`, `zukomp_api.c`, `zukomp_test.c` or `zuarchive.c`. So there are two ways to consume zukomp from C, with opposite dependency shapes:

| | table (`zukomp_get_api`) | archive (`libzukomp.a`) |
|---|---|---|
| `DESCRIPTION` | `Imports:` **and** `LinkingTo:` | `LinkingTo:` only |
| `NAMESPACE` | an `importFrom()`/`import()` directive | nothing |
| Header | `inst/include/zukomp.h`, no miniz type in sight | `zukomp.h` for the codecs; `miniz.h` for ZIP; `zuarchive.h` for the archive layer; all off the same `LinkingTo` include path |
| The codecs | `zukomp_api()` (`zukomp-r.h`) | `zukomp_static_api()` (`zukomp.h`) |
| The archive layer (#208) | `zuarchive_api()` (`zuarchive-r.h`) | `zuarchive_static_api()` (`zuarchive.h`) |
| Symbols | resolved at run time by `R_GetCCallable()` | linked into the consumer's own shared object |
| zukomp at run time | must be installed **and** loadable | need not be installed at all |
| A zukomp fix reaches it | on zukomp's upgrade alone | only when the consumer is reinstalled |
| Fixture | `tools/zukomptest` (both tables since #208) | `tools/zukomplink` (codecs, ZIP); `tools/zuarchivelink` (the archive layer) |

The archive exists for a C library written against miniz's ZIP reader that cannot be retargeted onto a byte-buffer codec registry — `xlsxio` in `zuxlsx` is the case that prompted it, reading the parts of an `.xlsx`. It needs `mz_zip_reader_init_file`, `mz_zip_reader_locate_file_v2` and the extraction iterator, none of which the table offers ~~and none of which `zukomp.so` contains: keeping the ZIP code inside the archive alone is what lets `test-abi.R`'s "no ZIP archive symbol survives the trim" stay true of the shared object R actually loads~~. *Since #208 (decision 37) `zukomp.so` contains them too, hidden, because `archive_*()` calls them; the table still offers none of them, and the shared object still exports `R_init_zukomp` alone.*

*Amended 2026-12-02 (#173, decision 36): the archive carries the codecs.* `const zukomp_api_v1 *zukomp_static_api(void)`, declared in `zukomp.h` beside the table's type and defined only in the archive, returns a `const` table over the archive's own compilation of the core: the same `zu_*` functions as `zukomp.so`'s table, slot for slot, over a registry that is a `const` array of the nine built-in codecs. Nothing is registered at load, so there is no initialisation call, and the archive holds no writable global at all (the registry is const, the two test seams are compile-time constants there, and the zero-capacity output stubs are `const`); `test-linking.R` audits the archive's `.data`/`.bss`/common/TLS sections for it as zuarrow's `test-abi.R` does its own. **#146's position:** the static table is complete and immutable, so registration does not apply to it -- its `register_codec` refuses every vtable with `ZU_ERR_UNSUPPORTED`. A satellite codec is for the shared object's table. **ABI:** `ZUKOMP_ABI_VERSION` stays 1. The accessor is a new declaration and changes the meaning of none; the table it returns has the v1 layout, and the codecs it lists are discovered at run time as the header already says. The archive's copies of zstd, lz4 and snappy are renamed (§14). What it costs every consumer that links it: the archive grows from 302 KB to 4.3 MB on macOS x86_64 at `-O2 -g` (114 KB to 1.1 MB without debug information); code and read-only data from 84 KB to 880 KB. Proven by `tools/zukomplink` (every codec through the static table, the reference-encoded fixtures, with zukomp uninstalled), `tools/check-static-differential.R` (identical bytes by either route, requirement 8 of #173) and `make -C ctest static-asan` (the archive's objects under ASan and UBSan, with no R).

*Amended 2026-12-02 (#174, decision 34):* the archive carries miniz's ZIP **writer** as well. It was reader-only, and writing was out of scope for anything consuming it, until zuarchive (its design D1) chose to link this archive for both directions rather than vendor a second miniz. ~~`zukomp.so` is unchanged: still no `mz_zip_*` at all.~~ (Until #208: decision 37 links this compilation into the shared object.) The writer comes with `-UMINIZ_NO_ARCHIVE_WRITING_APIS` and `-DMINIZ_NO_CLOCK` on the archive's compilation only, and costs the archive about 87 KB (215 KB to 302 KB, macOS arm64).

There is no `configure`-free way to point at the archive — `LinkingTo` adds `<pkg>/include` to `CLINK_CPPFLAGS` but has no library equivalent, and `$(shell ...)` in `Makevars` would force `SystemRequirements: GNU make`, which §12 forbids. So an archive consumer resolves the library directory in its own `configure` and substitutes it into `src/Makevars.in`.

**The resolution is `system.file("lib", .Platform$r_arch, package = "zukomp")` with a fallback to plain `lib`, and both halves are load-bearing.** `src/install.libs.R` installs the archive under `R_ARCH`, because it is architecture-specific object code and an arch-neutral path let a multi-arch install's second architecture overwrite the first. `R_ARCH` is empty on every single-arch platform, so this is plain `lib/` there and `lib/x64/` on Windows — which means a consumer that hardcodes `lib` works everywhere it is likely to be tested by hand and fails only on Windows. The fallback keeps it correct against a sibling that has not moved (`zuxml` still installs to a plain `lib`) and against a future zukomp that moves back. Note `r_arch` carries no leading slash where `R_ARCH` does, so they are `file.path()`ed rather than pasted.

`tools/zukomplink` is that shape, mirroring `zuxlsx/configure` — which is a real file in a shipped package rather than a hypothetical, so it is the thing to copy from when it changes. `zuxlsx` resolves two archives in one pass (`zuxml`'s as well) and is otherwise the same script.

Two caveats that `tools/check-linking.sh` checks rather than trusting the build for. On macOS R links a package `.so` with `-undefined dynamic_lookup`, so an archive consumer whose `PKG_LIBS` is wrong still links; here it then fails at `dlopen` (miniz is not a system library, so nothing satisfies `mz_*`), but the `nm -u` audit is kept because it is the only thing that would catch `zukomp.so` being widened to export `mz_zip_*` and the fixture silently resolving against that instead. And `MINIZ_NO_ZLIB_COMPATIBLE_NAMES` must be repeated by the consumer: it is the one define from zukomp's trim that changes a declaration the consumer can reach, and without it `miniz.h` `#define`s `compress`, `crc32` and `adler32` over the consumer's translation unit, colliding with the zlib R itself links. `MINIZ_NO_CLOCK` need not be repeated, and repeating it is harmless: it is in `miniz.c` only and changes no declaration. Since #174 `check-linking.sh` also has the fixture write through `mz_zip_writer_*`, read it back, hand it to Python's `zipfile` and `unzip -t`, and asserts the fixture's shared object exports no `mz_` symbol.

### The archive layer (#208, decision 37)

zuarchive's C interface came with it, in the same two modes and under zukomp's name.

- **Compiled once.** The archive layer's objects (`src/zuar/`) are built once and linked into both `zukomp.so` and `libzukomp.a`, as zuarchive built them once for its own shared object and archive. The one thing they take from zukomp, the codec table, comes through `zuar_int_codec_api()`. `zukomp_api.c` defines it for the shared object, returning the table over the live registry, so `archive_read()` and `komp_decompress()` decode with the same codecs. `archive/zukomp_static.c` defines it for the archive, returning the const table, so the archive layer runs with no R. `zuarchive_get_api()` and `zuarchive_static_api()` therefore still return one table, and `test-archive-capi.R`'s identity check stays an identity check.
- **The table route.** `R_init_zukomp` registers `zuarchive_get_api` under `"zukomp"`, and `zuarchive_api()` in `zuarchive-r.h` resolves it with `R_GetCCallable("zukomp", ...)`. A consumer needs `Imports:` and `LinkingTo: zukomp`, as for the codec table. `tools/zukomptest` proves the lookup from another package (`test-archive-route.R`, compared with `archive_read()`).
- **The archive route.** A consumer links `libzukomp.a` alone; there is no `libzuarchive.a` and no second library to order on the link line. `zuarchive.h` needs no other header. `tools/zuarchivelink` is that consumer, with `LinkingTo: zukomp` only, driven by `tools/zuar/check-linking.sh` from `tools/check-linking.sh`, which also checks that a codec-only consumer (`tools/zukomplink`) pulls in no archive-layer object.
- **Names.** The archive layer keeps its prefixes: `zuar_` for the core and `zuarchive_` for the table and the `.Call` glue, registered as `C_zuarchive_*`. `test-linking.R` allows both in the archive beside `zu_` and `zukompv_`.

---

## 16. `zuhttp` integration contract

> **Status 2026-09-22: the published contract for any HTTP client, and no client follows it today.** It was written for `zuhttp`, and `zuhttp` does not consume zukomp: its D-7 links system zlib (accepted 2026-09-07), and its own `zu_inflate.c` implements the `deflate` zlib-or-raw decision and both limits of point 4 directly on zlib. The four points below stay as written, because they are what zukomp promises a table-mode HTTP client, and `tools/zukomptest` proves each of them through the published ABI. Where they say `zuhttp`, read "the client". A first real consumer is tracked in [#32](https://github.com/pedrobtz/zukomp/issues/32); a brotli or zstd satellite is the likeliest reason for one to appear, since R ships neither.

```
Imports:   zukomp     # loads the DLL, provides the C-callables
LinkingTo: zukomp     # provides zukomp.h
```

with an `importFrom(zukomp, ...)` directive in `NAMESPACE` (see §15).

Four contract points, in the order `zuhttp` will hit them:

1. **`Accept-Encoding` is derived, not hardcoded.** `zuhttp` builds the header by walking `zu_codec_list()` and taking each codec's `content_encoding` where `ZU_CAN_DECODE` is set. Install `zukomp.brotli` and `br` appears in outgoing requests with no change to `zuhttp`.
2. **Multiple content-codings are legal.** `Content-Encoding: gzip, br` means decode right-to-left. `zuhttp` chains decoders; `zukomp` provides the primitives and a documented chaining recipe, and enforces `max_output` per stage. A cap on the *number* of stages belongs in `zuhttp`.
3. **`deflate` ambiguity is `zuhttp`'s policy.** Try `ZU_CODEC_ZLIB`; on a `zukomp_invalid_data` / `ZU_ERR_INVALID_DATA` failure at the very first byte, optionally retry as `ZU_CODEC_DEFLATE_RAW`. This quirk does not enter the codec package.
4. **Limits are set by `zuhttp`, enforced by `zukomp`.** `zuhttp`'s design already lists `max_decompressed_bytes` and `max_decompression_ratio` as configuration; those map directly to `zu_decoder_opts.max_output` and `.max_ratio`. Ratio capping is therefore a v1 feature here, not a future one.

No miniz symbol, and no vendored-codec symbol of any kind, appears in `zuhttp` source.

---

## 17. DEFLATE family specifics

**gzip wrapper is ours.** Expect miniz to provide no RFC 1952 handling in its codec APIs — its zlib-compatibility layer has no `windowBits`-style gzip mode — so `zu_gzip.c` implements the wrapper and delegates the payload to miniz, using `mz_crc32`/`mz_adler32` for checksums. Verified against the pinned version during vendoring; if a future miniz supplies it, the wrapper is deleted, not worked around.

Decode must handle the full header, not the minimal 10 bytes: `FEXTRA`, `FNAME`, `FCOMMENT`, and `FHCRC` when present. The wrapper is small, separately fuzzed, and the single most likely place for a parser bug.

**Concatenated members: supported in v1.** RFC 1952 permits them and standard tools produce them. Whole-buffer output concatenates member payloads; streaming continues transparently into the next member. Retrofitting this into a finished state machine is worse than building it in, which is why it is not deferred.

**Trailing bytes.** `zu_buffer.src_pos` after `ZU_STREAM_END` tells the caller exactly how much was consumed (with the one exception decision 29 records, §8), so `zuhttp` can distinguish "stream complete" from "stream complete, junk follows". Whole-buffer R functions reject unconsumed trailing bytes with `zukomp_trailing_bytes` unless the format permits them (a following gzip member). `ZU_DEC_REJECT_TRAILING` controls this at the C level.

**Checksums** are verified, always, and produce `ZU_ERR_CHECKSUM` distinctly from `ZU_ERR_INVALID_DATA`. gzip additionally validates ISIZE. Raw DEFLATE has no checksum — this is a documented property of the format, and a reason `auto` will not guess it.

---

## 18. Determinism

Default gzip output uses `mtime = 0`, `OS = 255` (unknown), no filename, no comment, so:

```r
identical(komp_compress(x, "gzip"), komp_compress(x, "gzip"))
```

holds, and holds across platforms.

**The guarantee is scoped to a fixed `zukomp` version.** Compressed bytes may change when a vendored codec is updated. Deterministic output is for reproducible builds, stable test fixtures, and cache *validation* — it is **not** a content hash, and the documentation says so in those words. The previous draft advertised "hashes" as a use case without this caveat.

---

## 19. Thread safety

> **Stated as the table's contract and tested, 2026-11-20 (#133).** zugodb calls `zukomp_api_v1` from its SQL engine's worker threads, and qio's carquet decodes pages on a worker pool of its own (qio#17), so this section stopped being a description of the code and became a promise in `zukomp.h`, made before 0.2.0 because a quick 0.2.1 is slow under CRAN's cadence.

**The contract** (`zukomp.h`, above the functions). Every function the table reaches except `zu_register_codec()` may be called from any thread:

- It calls no R API: no `Rf_error()`, `R_alloc()`, `PROTECT`, warning or `R_CheckUserInterrupt()`. It allocates with `malloc` (miniz, zstd and lz4 on their default allocators).
- It returns a status and never unwinds: no `longjmp`, no `abort`, whatever the input (§13; `MINIZ_NO_ASSERT`, and `NDEBUG` restated for lz4).
- Distinct encoders and decoders may be used concurrently, on any number of threads; one stream, one thread at a time. A stream may move between threads under the caller's own synchronisation.
- `zu_register_codec()` is load time only, from `R_init_*`, before any stream exists. Resolving the table is R API as well: `zukomp_api()` (`zukomp-r.h`) runs on R's main thread, and the pointer it returns is good on any thread for the session.
- `zukomp_static_api()` (#173) needs neither: it is not R API, it may be called on any thread from the first call, and its table's registry is a `const` array that nothing writes. `ctest/test_static.c` starts four threads on it before anything else runs.

**The audit behind it** (2026-11-20). The table's twenty slots are the `zu_*` functions themselves, no wrappers (`src/zukomp_api.c`; `zu_test_api_table_identity()` asserts it slot by slot). Those live in `src/zu_*.c` and `src/codec_*.c`, which include no R header (ctest and the fuzzers compile them without R). Process-wide state:

- The registry, written only by `zu_register_codec()` and read-only afterwards, and its generation counter, read only by the R glue.
- `const` tables: the declared codecs, the magic numbers, the built-in vtables.
- The writable one-byte statics `codec_deflate.c`, `codec_zstd.c` and `codec_lz4.c` hand a library in place of a NULL output pointer. They are only ever passed with zero capacity, so nothing writes them.
- Test seams, read on every call and written only by test-only `.Call` entry points on R's main thread: `zu_int_deflate_set_test_slice()` and `zu_int_lz4b_set_test_ceilings()`. They are outside the contract: a test must not move them while another thread decodes. `zu_int_*_inject()` writes a field of the one handle it is given.
- In the vendored libraries, only debug-build statics (lz4's `g_debuglog_enable`, `DEBUGLEVEL` code in zstd) and zstd's thread-pool stub, which is compiled in but unreachable because `ZSTD_MULTITHREAD` is off. Each stream owns its own `ZSTD_CCtx`/`ZSTD_DCtx`, `LZ4F_*` context or `mz_stream`.

`zu_int_outbuf_live` and `zu_int_stream_live` in `src/zu_whole.c` are plain `static long` counters, mutated on every whole-buffer call. They are not thread-safe and need not be: `zu_whole.c` is R glue, reached only from `.Call` on R's main thread, and no table function touches it.

**The test** (decision 33). One body, `tools/zukomptest/src/zkt_threads.h`, compiled twice: by the table fixture, which calls it through the `zukomp_api_v1` it fetched with `zukomp_api()`, on Linux, macOS and Windows (`tools/ci/consumer.sh`); and by ctest (`ctest/test_threads.c`), through the same `zu_*` functions with no R in the process, under `-Werror`, ASan + UBSan, `-m32` and ThreadSanitizer (`make -C ctest tsan`, the `ctest` job). Threads decode and encode zstd, lz4-frame and lz4-block, each with its own decoder and encoder per codec reused through reset, and compare every output with the single-threaded one. `make -C ctest tsan-negative` builds the same test with every thread sharing one set of states and passes only if ThreadSanitizer reports the race.

- Global tables are immutable and statically initialized.
- The R-level API is single-threaded, as all of R is.

---

## 20. Security model

Compressed input is untrusted input; `zuhttp` will feed this package arbitrary bytes from the internet.

- Validate every wrapper header before acting on it.
- Verify every available checksum.
- Check every integer conversion and every buffer arithmetic operation (`zu_add`, `zu_mul`, `zu_grow`).
- Never allocate based on a size claimed by the input. gzip's ISIZE is *validated against* actual output, never used to size a buffer.

  *Two codecs added in #55 strain this rule, and are bounded rather than exempted.* A zstd frame header declares a window that libzstd allocates before producing any output; zukomp lowers libzstd's ceiling (128 MiB by default) to the power of two at or above `max_output`, never below 8 MiB -- the largest window levels 1 to 19 select without a known size -- and a larger claim is `ZU_ERR_OUTPUT_LIMIT` when that lowered ceiling refused it, `ZU_ERR_UNSUPPORTED` when the ceiling is the build's own -- with no limit set, or a limit above 2^26, which rounds to the build's 2^27 -- since then no limit could admit the frame. libzstd reports only that the window was too large, not the window, so the class says which ceiling refused the frame, not whether the build's would also have: under a limit of 2^26 or less, a 2^28 window is over the limit. The claim is the smaller of the window and the frame's declared content size, because that is what libzstd's streaming buffer costs (`ZSTD_decodingBufferSize_internal()`); a frame declaring a content size within the ceiling is decoded under libzstd's largest window. Refusing on the window alone, as libzstd does, made the verdict depend on chunking, since libzstd's single-pass path never checks the window and is taken only when the first call's output room covers the content (#119). `codec_zstd.c` therefore collects each frame header before handing it to libzstd, which also keeps every frame off that path. An `lz4-block` decoder told nothing about the size has to find it: it decodes into a capacity that grows 4x per attempt, stops at the first capacity at which the block is malformed (checked with liblz4's partial decoder, so garbage fails at a small allocation), and never grows past `max_output` or the 255x expansion the format allows. The caller-supplied `expected_size` (§8) removes the search, and is checked against `max_output` before allocating. `snappy-raw` *(#173, decision 35)* declares its length in its first five bytes and is decoded whole, so the declared length is checked against `max_output`, `expected_size` and the 22x expansion a valid block can reach before the output is allocated, and the first two as soon as the length's bytes arrive, before more input is held; the input held is capped at the most a valid block of that length can occupy, six bytes per declared byte (#186).
- An LZ4 match offset of 0 is invalid per the block format, and liblz4 1.10.0 decodes it as zero bytes rather than rejecting it -- the reference behaviour the format document describes. That is a recorded deviation (`test-lz4.R` pins it). The property that matters, and which the test asserts, is the other half: a match never copies whatever the output buffer held, which for zukomp's `malloc`'d sink would be heap contents -- the class of bug `0002-validate-match-distance.patch` fixed for DEFLATE.
- Enforce `max_output` and `max_ratio` in the core driver so no codec can bypass them.
- No recursive parsing anywhere.
- Continuous fuzzing with ASan/UBSan; MSan where practical.
- The ZIP reader `libzukomp.a` ships is untrusted-input code too, though no R call reaches it: `zuxlsx` hands it `.xlsx` files from anywhere. `fuzz_zip_reader` drives it the way a consumer does -- open from memory, stat, locate, extract through the iterator, into memory and through a write callback -- and holds it to oracles beyond "no crash": a refusal carries an `mz_zip_error`, a success delivers exactly the declared size with the declared CRC-32, and the three extraction paths agree (§22 decision 21).
- Track upstream security advisories for every vendored source listed in `manifest.tsv`.

`max_ratio` is off by default: legitimate highly-compressible data routinely exceeds any safe-looking threshold. `zuhttp` sets its own.

---

## 21. Portability

Builds with the ordinary R toolchain on Windows (Rtools/MinGW), macOS, Linux, and other Unix where R builds. No configure-time external dependency, no CMake, no Meson, no system zlib. 32- and 64-bit, little- and big-endian. Header fields are always assembled with explicit byte operations; host-endian integers are never memcpy'd into a wrapper header.

*Unverified as of 2026-09-22.* Every CI leg is 64-bit and little-endian, so the 32-bit and big-endian half of this paragraph is a design intent rather than a tested property. Adopting r-actions' `arch.yml` is [#12](https://github.com/pedrobtz/zukomp/issues/12); note that the targets `zucrypt` runs through it (i386, musl, aarch64) include no big-endian one, so that half needs an s390x target or should be dropped.

---

## 22. Decision log

Resolving the previous draft's fifteen open questions, so implementation is not blocked on debate:

| # | Question | Decision |
|---|---|---|
| 1 | Which miniz release? | Latest 3.x stable release, pinned by commit + sha256 in `manifest.tsv`. **Settled: 3.1.2**, commit `77d0dce`, internal `MZ_VERSION` 11.3.2. |
| 2 | Does miniz cover the gzip wrapper? | Assume **no**; `zu_gzip.c` owns RFC 1952. **Verified at vendoring time against 3.1.2: confirmed no.** `mz_deflateInit2`/`mz_inflateInit2` accept only `±MZ_DEFAULT_WINDOW_BITS` (zlib or raw); there is no `+16` gzip mode, and gzip appears nowhere in the codec APIs. |
| 3 | Smallest safe define set? | **Seven**, not five — the archive/stdio/time/zlib-names five (the archive pair counts twice), plus `MINIZ_NO_PNG_APIS` and `MINIZ_NO_ASSERT`, both of which work only through local patches (§12); re-validated per update. It said "Six" until `MINIZ_NO_ASSERT` was added after v1. |
| 4 | Concatenated gzip members in v1? | **Yes.** |
| 5 | Should `auto` try raw DEFLATE? | **No**, ever. Magic/predicate sniff only; error otherwise. |
| 6 | C symbol prefix? | `zu_` ABI, `zukomp_` entry points, `komp_` R exports. `zud_*` retired. |
| 7 | Default compress codec? | `gzip` — interoperates with everything. |
| 8 | Default `max_output`? | Finite: 1 GiB, overridable via `options(zukomp.max_output=)`; `Inf` is opt-in. |
| 9 | Deterministic gzip mandatory? | Default on, configurable via encoder flags. |
| 10 | R stream objects in v1? | No — C streaming only; R streams in phase 2. |
| 11 | Benchmark against system zlib? | Yes, benchmark only. Never a build dependency. |
| 12 | `tinfl`/`tdefl` direct, or the zlib-compat layer? | Start on the compat layer for correctness; the vtable makes swapping contained. Revisit with benchmarks. |
| 13 | gzip header CRC? | Parse and verify `FHCRC` when the flag is set. |
| 14 | Trailing bytes exposure? | `src_pos` + `ZU_DEC_REJECT_TRAILING` + `zukomp_trailing_bytes` (§17). |
| 15 | Expose version/feature info? | Yes — `komp_info()` and `komp_codecs()`; the latter is the capability contract. |
| 16 | Who owns the `zu_` C prefix? *(added 2026-09-22)* | **zukomp, family-wide** (§14). Siblings take their own prefix (`zux_`, `zuc_`) and must not use `zu_` even internally. `zuhttp`'s internal `zu_buffer`/`ZU_OK` collide with `zukomp.h`, so `zuhttp` renames ([pedrobtz/zuhttp#15](https://github.com/pedrobtz/zuhttp/issues/15)); zukomp's prefix, being public ABI, stays. |
| 17 | Is codec registration part of the 0.1.0 ABI promise? And should `komp_codecs()` list codecs with no implementation? *(decided 2026-09-24, #33)* | **Registration ships as experimental**: `zu_register_codec()` and `zu_codec_vtable` stay in `zukomp.h` and the API table, marked in both places as outside the stability promise until a real satellite has used them (§10). The alternatives were removing them, which would have given up `tools/zukomptest`'s proof that core limits bind a third-party codec (criteria 10 and 12), and promising them stable before anything had consumed them. Removing a table entry after release costs ABI 2, while an experimental label costs nothing to lift. **Reserved rows stay** in `komp_codecs()` with `available = FALSE`, so `komp_codec_available("zstd")` is `FALSE` rather than an error. Their error message stops claiming the codec "ships in a separate package": none exists, so it now says no implementation has been released. The enum values stay reserved either way. *Amended 2026-10-21 (#55):* zstd, `lz4-frame` and `lz4-block` are now built in (decision 18), so the reserved rows are brotli and the two Snappy codecs, and brotli is the example the tests use. Registration stays experimental: no satellite has used it yet. |
| 18 | Ship zstd and LZ4 as satellites, or in the core? *(decided 2026-10-21, #55)* | **In the core** (§11). The satellite grounds -- tarball size, licence bookkeeping, C++ -- do not hold for two small C libraries under BSD licences, and every consumer (qio, zuarrow, zurds, zuhttp's optional `zstd`) wants both. Ids and vtables are the reserved ones. Brotli and Snappy stay satellites. |
| 19 | Where does `lz4-block`'s expected output size go? *(decided 2026-10-21, #55)* | **An appended `zu_decoder_opts.expected_size`, gated by `ZU_DEC_EXPECTED_SIZE`, enforced by the core for every codec** (§8). Not a codec-specific option, not a new `zu_decompress_one()` argument (that is ABI 2). A flag rather than a sentinel because 0 is a real size and old callers' structs are zero-filled. No ABI bump. |
| 20 | A DEFLATE decoder with no output room left and no input left: is it over the limit, or waiting for its end-of-block code? *(decided 2026-11-10, #64)* | **Waiting, until `ZU_FINISH`.** With input left it is output-starved and the driver's limit stands. With none, before `ZU_FINISH`, `codec_deflate.c` asks for input: a stream ending exactly at `max_output` or the expected size (§8) has its end-of-block code or trailer in the next chunk, and answering "output" turned it into `ZU_ERR_OUTPUT_LIMIT`/`ZU_ERR_INVALID_DATA` at ordinary chunk sizes. This is the stall the framed codecs settle with `zu_int_frames_stalled()`, without the probe: `mz_inflate()` decodes into its own dictionary whatever room the caller gives it, so offered input is always taken and output it holds back reappears as a stall with input left. `test-limit-edges.R` sweeps every input chunking. |
| 21 | A DEFLATE block that can never end: an input error, or the output limit's to catch? *(decided 2026-11-10, #74)* | **An input error, raised before any output.** A dynamic block whose literal/length table gives symbol 256 no code cannot end (RFC 1951 3.2.5); zlib rejects the table when it reads it. Upstream tinfl decoded the block's literals, so the class depended on delivery: `ZU_ERR_INVALID_DATA` for a whole buffer, `ZU_ERR_OUTPUT_LIMIT` after as much output as the cap allowed at one-byte chunks, and unbounded output for a native caller with no cap. `tools/patches/miniz/0004-reject-missing-end-of-block.patch` adds zlib's check. The review's interim proposal, mapping "`ZU_FINISH`, input spent, no progress" to invalid data in `codec_deflate.c`, is not taken: that stall already is `ZU_ERR_INVALID_DATA` with output room, and with none it arises only while miniz holds decoded bytes, where the limit is the right answer (decision 20); the bomb never stalled, it kept producing. `test-malformed.R` asserts each vector's one class, at every input chunking. |
| 22 | Is `max_ratio` a limit on the final ratio, or on expansion while decoding? *(decided 2026-11-10, #80)* | **On expansion while decoding**, as `zu_decoder_process()` has always checked it: after every call, decoded bytes so far must not exceed `max_ratio` times compressed bytes consumed so far. The other reading, the final ratio only, would make the answer independent of chunking, but it guards nothing until the stream ends, and a C caller who sets `max_ratio` without `max_output` would have no bound at all on a bomb. The price is stated in `zukomp.h` and `komp_decompress()`'s documentation: a stream with a highly compressible prefix can be refused although its overall ratio is under the limit, and whether it is depends on how much input the codec takes per call, so on the input slices and the output window. 200 KB of zeros then 200 KB of random bytes, overall about 2:1, is refused at `max_ratio = 3` by every codec that decodes as input arrives, `komp_decompress()`'s fixed 64 KiB slices included, and accepted only in a single call with room for the whole output; `lz4-block`, which gathers all its input before producing anything, is always judged on the final ratio. `komp_decompress()`'s answer for given bytes is deterministic, because its slices are fixed. `test-limit-edges.R` pins both sides. A ratio breach also comes before the end-of-stream policies -- the trailing-bytes rule and an expected size the stream falls short of or runs past -- before the core's own `max_output` refusal, and before a codec's own error on the same call, because the breach is decided by output produced before any of them: a decode in small windows meets it on an earlier call, so a window that held the whole stream reporting the other error was the same bytes giving two classes (#68's sweep). An output limit the *codec* reports still wins -- zstd's window ceiling, lz4's block sizes -- since it comes with no output for the ratio to judge. The one difference that remains is a codec that delivers nothing until a checksum passes: libzstd and liblz4, given a whole frame and room for all of it, report the bad checksum with no output, so there is nothing for the ratio to judge. |
| 23 | How large an `lz4-block` input does each direction take? *(decided 2026-11-10, #77)* | **Each its own ceiling.** The compressor takes up to `LZ4_MAX_INPUT_SIZE` uncompressed bytes, and more is `ZU_ERR_INVALID_ARGUMENT`. The decoder takes a compressed block up to `INT_MAX` bytes, what liblz4's `int` length can carry, and more is `ZU_ERR_UNSUPPORTED`, as a zstd window past libzstd's own ceiling is: the block may be well-formed, this build cannot be handed it. Applying the compressor's ceiling to the decoder refused valid blocks: incompressible input at that ceiling compresses to `LZ4_COMPRESSBOUND` of it, 2,122,219,150 bytes. Every narrowing to `int` in `codec_lz4.c` is below one of the two. Both are straddled lowered (`zu_test_lz4b_ceilings()`, test-only), since the real ones need 2 GiB buffers. |
| 24 | What does an encoder owe when it reports the end of the stream? *(decided 2026-11-10, #73)* | **All of its input.** `mz_stream` counts bytes in `unsigned int`, so `codec_deflate.c` hands miniz at most 2^31 - 1 per call, and it passed `MZ_FINISH` with the first slice of a larger input: miniz ended the stream there, with a trailer over the prefix, so the output was a valid stream of the first 2^31 - 1 bytes and no checksum could tell. `MZ_FINISH` now goes to miniz only with the last slice. The core also enforces the property for every codec: an encoder that returns `ZU_STREAM_END` from the one-shot path or the whole-buffer driver with input unread is `ZU_ERR_INTERNAL`, never a short stream. A decoder may end early, since what follows is trailing data. The slice is straddled lowered (`zu_test_deflate_slice()`, test-only) and at 2^31 - 3 to 2^31 + 2 under `ZUKOMP_HUGE_TESTS`. |
| 25 | What does `zu_compress_bound()` answer for a size no codec could be handed? *(decided 2026-11-10, #85)* | **A refusal or a true bound, never a wrapped one.** liblz4's frame bound counts blocks in `unsigned` and answered 27 bytes for 2^48; `lz4-frame` now refuses sizes from 2^48 as `ZU_ERR_INVALID_ARGUMENT`, as `lz4-block` refuses sizes past `LZ4_MAX_INPUT_SIZE`. `test-one-shot-compress.R` asks every codec at sizes up to 2^53: each answer is at least the size and monotone, or a refusal. |
| 26 | How are `deflate-raw` and `lz4-block`, which have no command-line tool, compared with an external implementation? *(decided 2026-11-10, #69, #70)* | **In Python, in both directions.** zukomp → reference: `tools/check-interop.sh` (the `interop` job in `vendor.yaml`) reads zukomp's raw DEFLATE with `zlib` at `wbits=-15`, driven as a stream that must reach eof with no byte unused, because RFC 1951 data ends at the final block and a plain `zlib.decompress()` would ignore anything written after it; and reads zukomp's blocks with python-lz4's `lz4.block` and with a decoder written from the LZ4 block format, which also enforces the encoder's end-of-block rules (last sequence literals only, last 5 bytes literals, last match 12 bytes from the end) that liblz4's safe decoder does not check. python-lz4 is required there, not optional (`python3-lz4`). Reference → zukomp: python-lz4 blocks are committed fixtures under `tests/testthat/fixtures/lz4-block/` with provenance in `MANIFEST.tsv`, decoded by `test-interop.R` told and not told the size, at every chunk size. python-lz4 bundles liblz4 1.9.4, not the vendored 1.10.0, and the spec decoder shares no code with either. No fixture covers a block whose compressed size exceeds `LZ4_MAX_INPUT_SIZE` (#77): it needs a 2 GiB input. |
| 27 | Who covers the ZIP reader in `libzukomp.a` against hostile input: zukomp, or the consumer that links it? *(decided 2026-11-10, #37)* | **zukomp**, because it ships the object code and every archive consumer inherits its behaviour; `zuxlsx`'s fuzzer stays as the consumer's own. `fuzz/archive/fuzz_zip_reader.c` compiles `miniz.c` as `src/Makevars` compiles `miniz_zip.o` and runs with the other targets (libFuzzer, MSan, replay). Its seeds, `fuzz/corpus/zip/`, are written by Python's `zipfile` or derived from its output one named field at a time by `tools/make-zip-corpus.py`, and `MANIFEST.tsv` declares for each, from APPNOTE.TXT, whether a reader must read or refuse it. `tools/check-zip-reader.py` (fuzz.yaml's replay job) holds miniz and `zipfile` to that column and compares their entry lists and bytes. Deliberate differences are tables in that script: miniz refuses methods other than 0 and 8 (pinned); `zipfile` ignores the EOCD entry count and the declared uncompressed size (reported, not pinned, since it is the reference's and varies by release). The first runs found five miniz bugs, fixed by `0005-zip-reader-hostile-input.patch` (#92). |
| 28 | What does a handle do after an error, after the end, or after `ZU_FINISH`? *(decided 2026-11-10, #71, #83)* | **The core's handle lifecycle, the same for every codec** (§9): a stream's first error is sticky -- every later `process()` returns it and moves nothing -- until a successful reset; a call refused before the stream sees it (bad buffer, unsupported flush, `ZU_RUN` after `ZU_FINISH`, input to an ended encoder) is not recorded; after the end an empty call is `ZU_STREAM_END` again and decoder input is `ZU_ERR_TRAILING` under `ZU_DEC_REJECT_TRAILING`; a codec-failed reset fails the handle; free is always safe. Rejected: leaving it to each codec, which gave three behaviours, among them an error followed by `ZU_STREAM_END`. No ABI change: unspecified behaviour became specified. |
| 29 | Is `src_pos` exact at the end of a stream? *(decided 2026-11-10, #79)* | **Yes, except under `ZU_DEC_CONCAT_MEMBERS` when the next magic straddles a buffer boundary** (§8): then up to the magic's length less one byte (gzip 1, zstd and lz4-frame 3) may be counted that a later buffer disproves. Rejected: returning the held prefix on `ZU_STREAM_END`, which needs a `zu_buffer` field (ABI 2), and not consuming undecided bytes, which makes a caller that refills only a spent buffer spin. A caller needing the exact end decodes without concatenation and continues members itself. |
| 30 | What does a fuzz target check beyond "no crash"? *(decided 2026-11-10, #68, #81)* | **Each target compares zukomp with something that knows the answer, and aborts on a difference** (`fuzz/fuzz_oracle.h`). The DEFLATE family is checked against **system zlib, linked into the fuzz build only** (decision 11's rule, extended from benchmarks to fuzzing; never a package dependency, #36). zstd is checked against libzstd's one-shot decoder, lz4-frame against liblz4's frame decoder given the whole input, and lz4-block against `LZ4_decompress_safe()` at the exact decoded size. The gzip header parser is checked against an independent RFC 1952 reader, and detection against the formats' magic numbers. Split decodes are checked against whole ones, and so are both `ZU_FINISH` orders and the limits at the decoded size. Encoders are checked by a round trip through zukomp and the reference. The fuzz build reads its defines from `src/Makevars`, so it builds what ships. The oracles compare verdicts (accept or refuse) and bytes, never error classes, because two decoders may name one fault differently. A documented zukomp refusal the reference lacks is excused only in its exact shape. An open bug's exemption cites its issue, and a seed sits inside it. |
| 31 | How is fuzz reach measured, and with whose workflow? *(decided 2026-11-10, #67)* | **zukomp's own `fuzz/reach.sh`, in `fuzz.yaml`'s `reach` job, against per-file line floors in `fuzz/reach-floor.tsv`.** The floors sit a little under the measured figures, plus a total floor. It replays the corpus through coverage builds of the same drivers and reports lines, branch outcomes, functions never entered, one-sided conditions and unreached lines for `src/` minus the vendored libraries. r-actions' `fuzz.yml` reach step was not used: it builds one harness from a source glob, and zukomp's targets need `fuzz/build.sh`'s per-library defines (two `XXH_NAMESPACE`s). Reach is not evidence of correctness; the oracles are. |
| 32 | What does the ABI version promise, and who catches a consumer newer than its zukomp? *(decided 2026-11-11)* | **The version marks a break; `struct_size` carries appends.** `ZUKOMP_ABI_VERSION` changes only when an existing declaration changes meaning (`zukomp.h`), so `zukomp_get_api()` serves only the exact version asked for: a v1 consumer handed a build whose declarations mean something else -- a `zu_buffer` grown a field, an argument added -- could not be protected by anything in the table. Appends bump nothing and are what `struct_size` is for: the older consumer reads the fields it knows, and `zukomp-r.h`'s resolver refuses a table smaller than the struct it was compiled against, the one case an append leaves -- a consumer built against a newer header than the zukomp it meets. Rejected: serving every version up to the build's own, which reads "version" as "append" and contradicts decisions 17, 19 and 29. `zukomp-r.h` had described the version as the append mechanism; that comment was the defect. |
| 33 | Where does the thread contract's test run: in `zukomp.so`, in the table fixture, or in the C suite? *(decided 2026-11-20, #133)* | **In the fixture and the C suite, from one body; not in `zukomp.so`.** A threaded `.Call` in `src/` would put `pthread_create` or `CreateThread` in the shipped object for code no user runs, against §12's "no non-portable thread APIs", and under CRAN's two-thread rule. The body is `tools/zukomptest/src/zkt_threads.h`. `tools/zukomptest` runs it through the real table on Linux, macOS and Windows: 2 threads, more with `ZUKOMP_TEST_THREADS`. ctest runs it through the same `zu_*` functions with no R, which proves "no R API" more strongly than a runtime check could, under ASan, UBSan, `-m32` and ThreadSanitizer: 8 threads, 4 rounds, and a permanent negative control that shares one set of states and must be reported. That is the only data-race detector available, because r-actions offers no TSan. zukomp's own suite checks with `zu_test_api_table_identity()` that every table slot is the `zu_*` function of its name, which is what lets the C-suite result stand for the table. `threadcheck.yml` is not used: no worker thread runs in zukomp's own testthat suite, so it would see nothing. "Passes on every CI leg" (#133) is read as passing wherever it runs: the `ctest` job and the three consumer legs, with the identity check on every R CMD check leg. |
| 34 | Does `libzukomp.a` carry miniz's ZIP writer, and how does it avoid the clock? *(decided 2026-12-02, #174)* | **Yes, in the archive only.** zuarchive's design D1 (maintainer, 2026-12-02) links this archive for ZIP rather than vendoring a second miniz, and its write stage needs `mz_zip_writer_*`; this reverses the reader-only line of §15 and #131's proposal to drop the archive APIs. The archive's compilation adds `-UMINIZ_NO_ARCHIVE_WRITING_APIS`; `zukomp.so` keeps its trim. `MINIZ_NO_TIME` cannot come back on, since the reader needs a real `m_time`, so with it off upstream's writer calls `time()` for a member given no time and `localtime()` for a given one: different bytes on every run and in every time zone, and a shared static `struct tm`. `tools/patches/miniz/0007-zip-writer-no-clock.patch` adds `MINIZ_NO_CLOCK`, defined for the archive only: no time given stores zero date and time fields (what `MINIZ_NO_TIME` stores), and a given `time_t` is converted to the DOS fields **in UTC** by integer arithmetic, clamped to 1980-01-01 00:00:00 .. 2107-12-31 23:59:58 as Python's `zipfile` does with `strict_timestamps=False`. UTC rather than local time because zuarchive promises identical bytes on every CI leg; the cost is an asymmetry a consumer must know: the reader still converts back with `mktime()`, in local time, so `m_time` equals the written time only where local time is UTC. The patch is in `miniz.c` only, so a consumer still defines `MINIZ_NO_ZLIB_COMPATIBLE_NAMES` and nothing else. File I/O stays (`mz_zip_writer_init_file()` and friends come with `MINIZ_NO_STDIO` off, as the reader's do); what CRAN's compiled-code check reads (stdout, stderr, `printf`, `abort`, `exit`, the RNG) is absent, and `test-linking.R` audits the archive's undefined symbols for those and for `time`/`localtime`. Carried by `tools/zukomplink` (round trip through each writer path, the fields read from the bytes against R's UTC calendar, identical bytes across time zones and to a committed `written.zip`) and `tools/check-zip-writer.py`. |
| 35 | Snappy: satellite or core? *(decided 2026-11-27 by the maintainer; implemented 2026-12-02, #173)* | **Core.** Reverses decision 18's Snappy half, whose only ground was "Snappy upstream is C++": carquet's C implementation of Google's format (v0.9.0, MIT over Google's BSD-style notice) is vendored as `src/vendor/snappy/` with two patches (no stdio; little-endian loads), and the framing format and its masked CRC-32C are written in `src/codec_snappy.c`. Chosen over the pedrobtz/carquet fork (untagged) and over writing a decoder from scratch: upstream is released, maintained, and qio already ships it. `snappy-raw` (21) is requested by name only; `snappy-frame` (20) is detected by its stream identifier. Decisions within the codec: an empty input is an empty frame stream (Go, Rust and python-snappy agree); a repeated stream identifier is ignored, so concatenation is native and `ZU_DEC_CONCAT_MEMBERS` has nothing to gate; the stream may end only between chunks; a compressed chunk body above 76,490 bytes, the most any encoder needs for 64 KiB, is `ZU_ERR_UNSUPPORTED`, not buffered; snappy-raw checks its declared length against `max_output`, `expected_size` and a 22x expansion bound before allocating. Oracles: Google's hand-written vectors and `baddata` files, python-snappy fixtures, round trips, and an independent reference decoder in the fuzz build (`fuzz/fuzz_snappy_ref.h`). *Amended 2026-12-23 (#186, #190):* snappy-raw's gather is bounded by the declared length too, because until then the checks ran only at `ZU_FINISH` and a streaming caller's `max_output` bounded nothing it held: a block declaring 4 GiB under `max_output = 10` was refused after 300 MB had been copied (review #181). The checks that more input cannot change (`max_output`, `expected_size`, the length's own encoding) now run on the call that completes the length, with nothing taken; the 22x bound still waits for `ZU_FINISH`, since more input raises it. And no byte is held past `used + 6 * len`, the most input a valid block declaring `len` bytes in a `used`-byte length can occupy: a literal of n bytes costs its tag, up to four length bytes (the format does not ask for the shortest that holds n, and carquet and Google's decoder take any) and n, so at most 6n, reached by the one-byte literal with four length bytes; a copy costs 2, 3 or 5 bytes for at least 1; no element yields nothing, and the decoder refuses input left after the declared length. A byte past that bound is `ZU_ERR_INVALID_DATA` as it arrives, so the input held is at most 5 + 6 * min(`max_output`, 2^32 - 1) bytes. The guard's own test reads the allocation it prevents (`zu_int_snappy_largest_request()`, a test seam outside the archive), since without the guard carquet refuses the same blocks with the same status, after a 4 GiB allocation. |
| 36 | Do the codecs go into `libzukomp.a`, and how is that archive kept safe to link? *(decided 2026-11-27 by the maintainer; implemented 2026-12-02, #173)* | **Yes, behind `const zukomp_api_v1 *zukomp_static_api(void)` in `zukomp.h`.** Reverses §15's "rejected alternative" for consumers whose decoding runs without R (zugodb, qio, zuarrow), which would otherwise need the loaded R package at run time. The archive is the same sources compiled a second time through two-line wrappers (`src/archive/`) that include `zu_archive.h` first: `ZU_INT_ARCHIVE` (a const, complete registry; no test seams), the ZIP layer's miniz flags, and a `zukompv_` prefix on every external symbol of the vendored zstd, lz4 and snappy, generated by `tools/make-archive-names.sh` (§14). miniz keeps its names (its header is installed and called by name). Everything has hidden visibility. No writable global: `test-linking.R` reads the sections. No R, stdio, `abort`, `exit` or RNG on any archive path: the `nm -u` audit. **#146:** the static table is complete and immutable; its `register_codec` returns `ZU_ERR_UNSUPPORTED`. **ABI:** unchanged at 1 -- a new declaration, no existing one changes meaning, and adding codecs appends nothing (decision 32). Size: 302 KB to 4.3 MB (macOS x86_64, `-O2 -g`). *Amended 2026-12-23 (#187):* because miniz keeps its names, a consumer of the archive must not link a second miniz, which would silently become the one the archive's DEFLATE family runs, without patches 0002, 0004 and 0006 (review #181 reproduced it); recorded in §14, documented in `zukomp.h` and the README, and held by a `tools/zukomplink` test over the malformed DEFLATE corpus. Renaming the codec path's miniz would remove the restriction and was not chosen here, since it changes this decision. |
| 37 | Does zuarchive join zukomp, and where do its R functions, its C interface and its ZIP layer go? *(decided 2026-12-29 by the maintainer; implemented 2026-12-30, #208)* | **Yes, for 0.3.0, as one package.** zuarchive 0.1.0 (pedrobtz/zuarchive `756425b`, never on CRAN) moves in with its history, as the merge plan's decisions 2 to 4 say (pedrobtz/packages `rfcs/plans/merge-zumsgpack-zuarchive.md`). Its design is the appendix `design-zuarchive.md`, with a section map; its decisions D1 to D6 hold as that map reads them. **R:** `archive_*()` are zukomp's exports. Condition classes and messages keep their `zuarchive` names in the move; renaming them is a separate change. **C:** `zuarchive.h` and `zuarchive-r.h` sit in `inst/include` beside `zukomp.h`, and `zuarchive_static_api()` is in `libzukomp.a`; there is no second static library. The registered route stays, under the package's name: `R_RegisterCCallable("zukomp", "zuarchive_get_api")`. The table is not folded into `zukomp_api_v1`: `zukomp_static_api()` returns that type, so every codec consumer would then link the archive layer. The objects are compiled once for both modes (§15, *The archive layer*). **ABI:** `ZUKOMP_ABI_VERSION` stays 1, since no declaration in `zukomp.h` changes. `ZUARCHIVE_ABI_VERSION` stays 1: zuarchive was never on CRAN and its route has no users. Only the package string the resolver passes changes; `zuarchive_get_api`, `zuarchive_api()`, `zuarchive_api_v1` and `zuarchive_static_api()` keep their names. **The ZIP layer in `zukomp.so`** (accepted by the maintainer, 2026-12-30): `archive_*()` runs from the shared object and calls miniz's ZIP reader and writer, so `zukomp.so` links `vendor/miniz/miniz_zip.o`, the archive's compilation, in place of the trimmed `miniz.o`. `MINIZ_NO_ARCHIVE_APIS` therefore no longer applies to the shared object. It was there to keep ZIP code out of an object with no use for it, and the object now has one. A second miniz beside the trimmed one would put two `tinfl` and `tdefl` under one set of names. What holds: the codecs still compile against the trim set (§12), no PNG writer or zlib name is compiled in, `R_init_zukomp` is the only export, and the ZIP layer is hidden. `fwrite` is now linked, as in the archive, because the archive layer writes files it opens; stdout and stderr stay banned. `komp_info()$build_flags` lists the linked miniz's defines, so `MINIZ_NO_ARCHIVE_APIS` leaves it and `MINIZ_NO_CLOCK` joins. Criterion 14 is amended (§24). **Cost,** measured on macOS x86_64 (Intel), R 4.6.2, Apple clang 17, `-O2 -g`, not on Ubuntu as #208 asked. Load time: `library(zukomp)` in a fresh `Rscript --vanilla`, timed with `bench::hires_time()` around the call, 100 runs of each build, alternating. The median went from 6.761 ms to 7.606 ms: +0.85 ms, +12.5%, with a 95% interval of 0.73 to 0.86 ms for the shift. By phase (medians): lazy-loading 0.27 to 0.35 ms (79 to 155 namespace objects), `dyn.load()` and `R_init_zukomp` 0.91 to 1.07 ms, listing the registered routines 0.28 to 0.45 ms. #208's budget was +10%; the maintainer revised it to "+10% or 1 ms, whichever is larger", and the merge is within it. Installed size: 5,520 KB to 6,100 KB (+580 KB, under the +3 MB budget); `zukomp.so` 977,040 to 1,124,688 bytes; `libzukomp.a` 4,337,360 to 4,642,856 bytes. Supersedes #131, which proposed handing the ZIP reader to zuarchive. |

New decisions this draft adds: the one-axis codec model (§3), codec-native levels (§4), core-enforced limits (§10), the core/satellite split (§11), cursor-style buffers and the flush enum (§8), lazy ABI resolution (§15), and the longjmp rules (§13).

---

## 23. MVP

```
registry + identity codec
vendored miniz (deflate-raw, zlib, gzip)
core stream driver with max_output / max_ratio
gzip wrapper incl. concatenated members and full header
komp_compress / komp_decompress / komp_detect / komp_codecs / komp_info
structured R conditions
registered C-callable versioned API table
external codec registration proven by a test consumer package
static ZIP-reader archive for LinkingTo-only consumers (post-v1)
both consumption modes proven by a fixture package each
test suite per the roadmap, fuzz harness, sanitizer CI
```

Deferred: R streaming objects, file helpers, connection wrappers, `komp_compress_text()`, dictionaries, real satellite codec packages.

---

## 24. Acceptance criteria

1. Builds from source on Windows, macOS, and Linux with no system compression library.
2. `identity`, `deflate-raw`, `zlib`, and `gzip` round-trip across the payload corpus at every valid level. *(Extended by #55 to `zstd`, `lz4-frame` and `lz4-block`, every non-negative level plus a sample of the negative acceleration range.)*
3. Output is accepted by external decoders, and external encoders' output is accepted here (fixture-based, offline).
4. Streaming is correct for arbitrary 1-byte input and output chunk boundaries, in both directions.
5. Every truncation position of every representative stream errors; none reports success.
6. Every checksum corruption is detected as `zukomp_checksum_error`.
7. `max_output` and `max_ratio` stop decompression deterministically, with the correct condition class.
8. Fuzzing under ASan/UBSan finds no memory-safety failure, and replaying the corpus under MSan finds no uninitialised read.

    > **Amended 2026-09-22.** As first written this named ASan and UBSan only, and those two cannot see an uninitialised read. The match-distance bug fixed by `0002-validate-match-distance.patch` was exactly that — decoded output read from a never-cleared `malloc`'d dictionary — and it passed this criterion as worded. The MSan replay in `fuzz.yaml`, behind a canary that must fail, is the detector for that class.
9. No vendored-codec type or symbol appears in `zukomp.h`, and a test asserts it.
10. A separate package consumes the ABI via `Imports` + `LinkingTo` **and registers its own codec**, proving extensibility rather than asserting it. *(`tools/zukomptest`; the table mode of §15.)*
11. `zuhttp` decodes gzip and deflate responses incrementally, without materializing whole compressed bodies. **[Deferred beyond 0.1.0 — not closable in this repository (`zuhttp` D-7: it links system zlib and does not consume zukomp). `tools/zukomptest` proves zukomp's half — 5 MB decoded through a reused 4 KiB sink via `zu_decoder_process()`. Tracked in [#32](https://github.com/pedrobtz/zukomp/issues/32).]** At v1 this read "open: `zuhttp` does not exist yet"; `zuhttp` did exist, and its first commit had already decided against the dependency.
12. Adding a codec requires no change to `zukomp.h`'s existing declarations and no ABI bump.
13. Vendored provenance is reproducible from `manifest.tsv` alone.
14. No archive, ZIP, or PNG symbol is reachable **from `zukomp.so`**, verified by a symbol-audit test.

    > **Amended after v1.** As first written this said "no archive, ZIP, or PNG symbol is reachable", full stop, and that is no longer true of the package as a whole: the installed `libzukomp.a` (`<pkg>/lib${R_ARCH}/`) contains the ZIP reader on purpose (§15, *Two consumption modes*). The criterion was always about the shared object R loads — that is what `test-abi.R` audits and what the sentence meant — so it is scoped rather than weakened. The archive getting a *second* compilation of `miniz.c`, instead of the first one being widened, is precisely what keeps this true of `zukomp.so`; `tests/testthat/test-linking.R` holds the complementary line for the archive, which must contain the ZIP **reader** and, since #174, the ZIP **writer** (it said "and no writer" until 2026-12-02, decision 34), no zlib-ABI name, no R glue, and no clock or banned libc symbol.
    >
    > **Amended 2026-12-30 (#208, decision 37).** The ZIP layer is now compiled into `zukomp.so` on purpose, for `archive_*()`, so "no ZIP symbol is reachable from `zukomp.so`" no longer holds. What the criterion now requires of the shared object: no PNG symbol and no zlib-ABI name compiled in, no `mz_zip_*` (and nothing but `R_init_zukomp`) exported, and no stdout, stderr, `abort`, `exit` or RNG symbol linked. `test-abi.R` checks each: its "no ZIP archive symbol survives the trim" became "the ZIP reader and writer archive_*() needs are linked in, hidden", which also asserts no exported `mz_zip` symbol. `test-linking.R`'s "the shared object and the archive stay different builds" now compares the codecs, the one part still compiled twice.

15. A separate package consumes the installed `libzukomp.a` (`<pkg>/lib${R_ARCH}/`) via `LinkingTo` **alone** — no `Imports`, no `importFrom`, zukomp not loadable at run time — and reads a real ZIP container through it. *(`tools/zukomplink`; the archive mode of §15, driven by `tools/check-linking.sh`.)*
16. *(Added 2026-12-02, #173.)* The same consumer decodes every built-in codec through `zukomp_static_api()`, with zukomp uninstalled, and gets the bytes `zukomp_api()` gives for every codec's fixtures and round trips (`tools/zukomplink`, `tools/check-static-differential.R`); the archive defines no unprefixed vendored symbol and no writable global (`test-linking.R`).

---

## 25. Positioning

> A small, portable, extensible compression package for R. One API over many codecs, vendored so there is no system dependency, with a stable C ABI other packages can build on.

It competes on dependency surface, portability, streaming correctness, predictable limits and errors, and downstream C reuse — not on beating tuned system zlib at throughput.

**`zukomp` is a codec registry that ships with DEFLATE, not a DEFLATE package with room for extras.**

---

## 26. Position in the `zu*` family (reviewed 2026-09-22)

This table is identical in all five repositories' design documents. Change it in all five
together, or not at all.

| | zukomp | zuxml | zucrypt | zuxlsx | zuhttp |
|---|---|---|---|---|---|
| Role | provider | provider | provider | consumer | standalone |
| R prefix | `komp_` | `xml_` | `crypt_` | `read_xlsx()`, `xlsx_` | `zu_` |
| Info function | `komp_info()` | `zuxml_info()` | `crypt_info()` | `zuxlsx_native()` ([zuxlsx#46](https://github.com/pedrobtz/zuxlsx/issues/46)) | `zu_info()` |
| Root condition class | `zukomp_error` | `zuxml_error` | `zucrypt_error` | `zuxlsx_error` | `zu_error` ([zuhttp#19](https://github.com/pedrobtz/zuhttp/issues/19)) |
| Public C prefix | `zu_` / `ZU_` | `zux_` / `ZUX_` | `zuc_` / `ZUC_` | none | none — but the internal C code uses `zu_` and collides with `zukomp.h` ([zuhttp#15](https://github.com/pedrobtz/zuhttp/issues/15)) |
| Registered table | `zukomp_get_api(version)` via `zukomp-r.h` | `zuxml_api_v2` via `ZUXML_DEFINE_API_GET` in `zuxml.h` ([zuxml#36](https://github.com/pedrobtz/zuxml/issues/36)) | `zucrypt_get_api(version)` via `zucrypt-r.h` | — | — |
| Table consumers today | none (fixture `tools/zukomptest`) | none (no fixture) | none (fixture `tests/consumer/zucrypttest`) | — | — |
| Static archive | `lib${R_ARCH}/libzukomp.a` + `miniz.h` | `lib/libzuxml.a` + `expat.h`, `expat_external.h` | `lib/libzucrypt.a` + `zucrypt.h` | — | — |
| Archive consumers today | zuxlsx (miniz ZIP reader only); zuarchive (reader and writer, #174); fixture `tools/zukomplink` | zuxlsx (xlsxio); fixture `tools/zuxmltest` | none; zuxlsx 0.2.0 agile decryption ([zuxlsx#22](https://github.com/pedrobtz/zuxlsx/issues/22)); no fixture package ([zucrypt#32](https://github.com/pedrobtz/zucrypt/issues/32)) | — | — |
| Upstream licence installed | `licenses/miniz-LICENSE` | no ([zuxml#42](https://github.com/pedrobtz/zuxml/issues/42)) | no ([zucrypt#33](https://github.com/pedrobtz/zucrypt/issues/33)) | Expat's and miniz's in `inst/licenses/`; xlsxio's not ([zuxlsx#62](https://github.com/pedrobtz/zuxlsx/issues/62)) | no: vendored picohttpparser and uriparser ([zuhttp#52](https://github.com/pedrobtz/zuhttp/issues/52)); zlib and TLS are system libraries |
| Symbols hidden (`$(C_VISIBILITY)`) | no ([zukomp#34](https://github.com/pedrobtz/zukomp/issues/34)) | no ([zuxml#39](https://github.com/pedrobtz/zuxml/issues/39)) | yes, audited | no | no ([zuhttp#15](https://github.com/pedrobtz/zuhttp/issues/15)) |
| r-actions pin | commit, v1.7.0 | mostly floating `@v1` ([zuxml#39](https://github.com/pedrobtz/zuxml/issues/39)) | commit, v1.9.0 | not used ([zuxlsx#44](https://github.com/pedrobtz/zuxlsx/issues/44)) | coverage only, `@v1` ([zuhttp#18](https://github.com/pedrobtz/zuhttp/issues/18)) |
| `Depends: R` | 4.0 | 4.1 | 4.1 | 4.1 | 3.5 |

*Noted 2026-12-30 (#208), in this document only.* zuarchive is no longer a consumer of `libzukomp.a` but part of zukomp (decision 37). So in zukomp's column, "Archive consumers today" is zuxlsx alone, with fixtures `tools/zukomplink` and `tools/zuarchivelink`. zuxlsx's `zuarchive-backend` branch moves to `libzukomp.a` alone in [zuxlsx#133](https://github.com/pedrobtz/zuxlsx/issues/133). "Static archive" gains `zuarchive.h`, and "Registered table" gains `zuarchive_get_api(version)` via `zuarchive-r.h`. The table above is left as the other four repositories have it, because it changes in all five or in none.

**Relationships, as decided rather than as hoped:**

- **zuhttp consumes no sibling in 0.x.** Compression is system zlib (zuhttp D-7, accepted
  2026-09-07). Pin digests come from the TLS backend: OpenSSL computes them today, and
  macOS and Windows refuse pins until SubjectPublicKeyInfo extraction lands
  ([zuhttp#4](https://github.com/pedrobtz/zuhttp/issues/4), [zuhttp#12](https://github.com/pedrobtz/zuhttp/issues/12)). zuxml could at most
  be a `Suggests:` for a future `zu_resp_xml()`. So zukomp's criterion 11 is deferred beyond 0.1.0
  ([zukomp#32](https://github.com/pedrobtz/zukomp/issues/32)), and zucrypt's hope of a
  table-mode consumer in zuhttp ([zucrypt#14](https://github.com/pedrobtz/zucrypt/issues/14))
  has no taker today.
- **zuxlsx is the only real consumer in the family**, and it consumes archives only: zuxml's
  Expat and zukomp's miniz ZIP reader now, and zucrypt's primitives for agile decryption in
  0.2.0. None of zukomp's codec registry, stream driver or `max_output`/`max_ratio` limits
  reaches zuxlsx. Standard (ECB) encryption is out of scope there, so zucrypt's ECB has no
  consumer ([zucrypt#29](https://github.com/pedrobtz/zucrypt/issues/29)).
- **No sibling uses any registered table.** All three tables are proven only by fixtures (or,
  for zuxml, not at all). That is an argument for keeping each table small and marked as the
  part most likely to change before a first consumer exists.
- **An archive fix reaches a consumer only when the consumer is rebuilt.** A security bump
  in Expat, miniz or TF-PSA-Crypto therefore means re-releasing zuxlsx too
  ([zuxlsx#15](https://github.com/pedrobtz/zuxlsx/issues/15)).

**Convergence targets** (each tracked where the change has to happen):

- Archives install under `lib${R_ARCH}`, with the upstream licence under `licenses/` and every
  `file.copy()` checked, as zukomp does ([zuxml#42](https://github.com/pedrobtz/zuxml/issues/42),
  [zucrypt#33](https://github.com/pedrobtz/zucrypt/issues/33)).
- Table resolvers follow `zukomp-r.h`: a pure-C99 `<pkg>.h`, which also holds the table's
  type, with an R-only `<pkg>-r.h`, a union cast of `DL_FUNC`, lazy resolution, and NULL on a
  version mismatch.
- Only `R_init_<pkg>` is exported from each shared object.
- Each consumer shape has one fixture package under `tools/` that runs on all three OSes.
  A plain `main()` does not count ([zucrypt#32](https://github.com/pedrobtz/zucrypt/issues/32)).
- Providers that zuxlsx tracks at `@main` build zuxlsx in CI
  ([zukomp#35](https://github.com/pedrobtz/zukomp/issues/35), [zuxml#39](https://github.com/pedrobtz/zuxml/issues/39)).
- `main` carries a `.9000` development version between releases, so a consumer can test a
  version instead of probing for files.
- **CRAN order:** zuxml and zukomp first, then zuxlsx 0.1.0. zucrypt must reach CRAN before
  zuxlsx 0.2.0 (decryption). zuhttp is independent.
