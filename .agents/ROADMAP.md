# zukomp Roadmap

Companion to [design-zukomp.md](design-zukomp.md). Every stage is small, independently verifiable, and leaves the package in a state where `R CMD check` passes and `devtools::test()` is green. Nothing here requires a big-bang integration.

**Rule for every stage:** it is not done until its verification block runs clean *and* the previous stages' tests still pass.

---

## Stage map

```mermaid
graph TD
    S0[0. Skeleton + CI] --> S1[1. Vendor miniz]
    S0 --> S2[2. Public header + core types]
    S1 --> S2
    S2 --> S3[3. Registry + identity codec]
    S3 --> S4[4. Stream driver + limits]
    S0 --> S5[5. Interop fixture corpus]
    S4 --> S6[6. deflate-raw + zlib]
    S5 --> S6
    S6 --> S7[7. gzip wrapper]
    S7 --> S8[8. Concatenated members + trailing bytes]
    S4 --> S9[9. R API + conditions]
    S6 --> S9
    S9 --> S10[10. Auto-detection]
    S3 --> S11[11. C-callable ABI table]
    S11 --> S12[12. External registration + consumer pkgs]
    S1 --> S12b[12b. Archive consumer]
    S12 --> S12b
    S9 --> S13[13. Memory-safety hardening]
    S8 --> S14[14. Fuzzing + sanitizer CI]
    S13 --> S14
    S12 --> S15[15. zuhttp integration spike]
    S14 --> S15
    S12b --> S16[16. Release 0.1.0]
    S15 --> S16
    S16 --> P2[Phase 2: R streams, files, benchmarks]
    P2 --> P3[Phase 3: satellite codecs]
```

Stages 5 and 11 are off the critical path and can be done whenever there is a spare afternoon. Stage 12 is the one that proves the package's central claim, so do not let it slide past Stage 15.

---

# Testing strategy

The strategy is fixed once, here, and every stage inherits it. Stage-specific tests are listed under each stage.

## Setup

```r
usethis::use_testthat(3)
```

`DESCRIPTION`:

```
Suggests:
    testthat (>= 3.2.0),
    withr
Config/testthat/edition: 3
Config/testthat/parallel: true
```

Parallel is safe because every test is self-sufficient (see below) and the only global state — the codec registry — is written at DLL init and read-only afterwards. If that ever stops being true, parallel must be turned off in the same commit.

`zukomp` itself imports only `utils`, which is base priority and adds no installable dependency. Test-only dependencies live in `Suggests` and are never referenced from `R/`.

## File layout

Tests mirror the source, one test file per R file and one per C module that has an R-visible surface:

```
tests/
├── testthat.R
└── testthat/
    ├── helper-corpus.R        # payload constructors
    ├── helper-expect.R        # custom expectations
    ├── helper-skip.R          # project skip conditions
    ├── setup-state.R          # global state inspector
    ├── fixtures/              # externally generated, committed, never regenerated at test time
    │   ├── gzip/
    │   ├── zlib/
    │   └── MANIFEST.tsv
    ├── _snaps/                # condition-message snapshots
    ├── test-codecs.R          # registry, komp_codecs(), availability
    ├── test-compress.R
    ├── test-decompress.R
    ├── test-detect.R
    ├── test-levels.R
    ├── test-limits.R          # max_output, max_ratio, overflow
    ├── test-conditions.R      # condition classes and metadata
    ├── test-gzip.R            # wrapper, header variants, members
    ├── test-stream.R          # chunk-boundary sweeps via the C harness
    ├── test-truncation.R
    ├── test-corruption.R
    ├── test-interop.R         # fixtures only, no external processes
    ├── test-abi.R             # symbol audit, header hygiene, status coverage
    └── test-linking.R         # the LinkingTo archive, audited from the installed package
```

## Design rules

**Self-sufficient.** Every test creates its own inputs inside the `test_that()` block. No ambient objects at file scope. Repetition beats cleverness here — when a truncation test fails at byte 217 you want the failing test to contain everything needed to reproduce it.

**Self-contained.** Anything that touches global state uses `withr::local_*()`. Randomised payloads use `withr::local_seed()` so a failure is reproducible from the test alone:

```r
test_that("gzip round-trips random bytes", {
  withr::local_seed(20260907)
  x <- new_payload("random", 64 * 1024)
  expect_roundtrip(x, "gzip")
})
```

**Class-based error assertions, never message matching.** Messages are allowed to be reworded; classes are the contract.

```r
expect_error(komp_decompress(z, "gzip"), class = "zukomp_checksum_error")
```

Message *wording* is covered separately by snapshots, so a rewording shows up as one reviewable snapshot diff instead of forty broken tests.

**Order independence.** `devtools::test(shuffle = TRUE)` is part of the definition of done for every stage. The registry makes ordering bugs plausible, so this matters more than usual.

**State leakage detection.** `tests/testthat/setup-state.R`:

```r
testthat::set_state_inspector(function() {
  list(
    options = options(),
    codecs  = if (exists("komp_codecs")) komp_codecs()$id else NULL
  )
})
```

This catches a test that registers a codec, or flips `zukomp.max_output`, and forgets to clean up.

## Helpers

`helper-corpus.R` — payload constructors rather than stored data, so tests are cheap and parameterisable:

```r
new_payload <- function(kind, n = 4096L) {
  switch(kind,
    empty        = raw(0),
    one_byte     = as.raw(0x7f),
    zeros        = raw(n),
    ones         = as.raw(rep(0xffL, n)),
    ascii        = charToRaw(substr(strrep("the quick brown fox jumps. ", n), 1L, n)),
    utf8         = charToRaw(enc2utf8(substr(strrep("café 中文 über ", n), 1L, n))),
    random       = as.raw(sample.int(256L, n, replace = TRUE) - 1L),
    structured   = charToRaw(paste0('{"id":', seq_len(n %/% 16L), ',"v":"x"}', collapse = ",")),
    stop("unknown payload kind: ", kind)
  )
}

payload_kinds <- function() {
  c("empty", "one_byte", "zeros", "ones", "ascii", "utf8", "random", "structured")
}
```

`helper-expect.R` — domain expectations that make failures readable:

```r
expect_roundtrip <- function(x, codec, level = NULL) {
  z <- komp_compress(x, codec = codec, level = level)
  expect_type(z, "raw")
  expect_identical(komp_decompress(z, codec = codec), x)
  invisible(z)
}

expect_chunked_roundtrip <- function(x, codec, in_chunk, out_chunk) {
  z <- komp_compress(x, codec = codec)
  got <- zu_test_stream(z, codec = codec, mode = "decode",
                        in_chunk = in_chunk, out_chunk = out_chunk)
  expect_identical(got, x)
}

expect_codec_error <- function(expr, class) {
  err <- expect_error(expr, class = class)
  expect_true(all(c("codec", "input_bytes", "output_bytes", "native_status") %in% names(err)))
  invisible(err)
}
```

`helper-skip.R`:

```r
skip_if_no_slow_tests <- function() {
  skip_on_cran()
  if (!identical(Sys.getenv("ZUKOMP_SLOW_TESTS"), "true")) {
    skip("set ZUKOMP_SLOW_TESTS=true to run exhaustive sweeps")
  }
}
```

## The C test harness

The R streaming API is phase 2, but chunk-boundary correctness must be tested from Stage 6 — that is precisely the property `zuhttp` depends on and the one that silently rots.

Ship an unexported, always-compiled `.Call` entry point:

```r
zu_test_stream(bytes, codec, mode = c("encode", "decode"),
               in_chunk, out_chunk, flush_every = NULL)
```

It drives the C stream driver with the requested input and output chunk sizes and returns the concatenated result. It is documented as internal, is not exported, and its `.Call` symbol name is prefixed `zukomp_test_`. This is the single most valuable piece of test infrastructure in the package.

## Fixtures: interop without external processes

Testing against system `gzip` or Python at test time fails on CRAN, which guarantees neither. Instead:

- `tools/make-fixtures.R` runs **offline, by a maintainer**, shelling out to `gzip`, `zlib`, Python, and `R`'s own `memCompress()`.
- It writes `tests/testthat/fixtures/<codec>/<name>.bin` plus the expected plaintext, and records generator + version + sha256 in `fixtures/MANIFEST.tsv`.
- Tests read them with `test_path()` and never regenerate:

```r
test_that("decodes gzip produced by external encoders", {
  manifest <- read.delim(test_path("fixtures", "MANIFEST.tsv"))
  for (i in seq_len(nrow(manifest))) {
    row <- manifest[i, ]
    if (row$codec != "gzip") next
    z <- readBin(test_path("fixtures", "gzip", row$file), "raw", row$bytes)
    expect_identical(komp_decompress(z, "gzip"), new_payload(row$payload, row$n),
                     info = row$generator)
  }
})
```

The corpus must include, at minimum: `gzip -1`/`-9`, gzip with `FNAME` (i.e. plain `gzip file`), gzip with `FCOMMENT`, gzip with `FEXTRA`, gzip with `FHCRC`, a multi-member concatenation, zlib at several levels, and raw DEFLATE from Python's `zlib.compressobj(wbits=-15)`.

The reverse direction — external decoders accepting `zukomp` output — is a maintainer script (`tools/check-interop.sh`) run in CI, not a testthat test.

## Test taxonomy

| family | shape | CRAN |
|---|---|---|
| round-trip grid | codec × payload kind × level ∈ {min, default, max} | yes, small `n` |
| chunk-boundary sweep | in/out ∈ {1, 2, 3, 7, 31, 32, 4096} + random splits | yes, subset |
| truncation sweep | every prefix length must error | sampled on CRAN, exhaustive off |
| corruption | flip bits in header / body / checksum / trailer | yes |
| limits | `max_output`, `max_ratio`, growth overflow | yes, tiny synthetic limits |
| detection | each codec's magic; negative cases must error | yes |
| registry | availability, unknown codec, duplicate registration | yes |
| conditions | class + metadata for each failure mode | yes |
| snapshots | message wording for each condition | yes |
| interop | committed fixtures | yes |
| large buffers | ≥ 64 MiB | **no** — `skip_if_no_slow_tests()` |
| ABI/symbol audit | no vendored symbol escapes | yes |

**CRAN budget: the full suite finishes in under 60 seconds.** Exhaustive sweeps live behind `skip_if_no_slow_tests()` and run in CI.

## Decompression-bomb tests use tiny limits

Never allocate large memory to prove a limit works:

```r
test_that("max_output stops a bomb", {
  bomb <- komp_compress(raw(10 * 1024^2), "gzip")   # ~10 MiB of zeros, tiny compressed
  expect_codec_error(
    komp_decompress(bomb, "gzip", max_output = 1024),
    "zukomp_output_limit"
  )
})
```

## What is deliberately not testthat

| concern | where |
|---|---|
| fuzzing (libFuzzer / AFL++) | `fuzz/`, `.Rbuildignore`d, CI job |
| ASan / UBSan | the r-actions `sanitizers.yml` in `native-checks.yaml` (R-hub containers, `asan: true`), plus `fuzz/build.sh --standalone` |
| MSan | `fuzz.yaml`, corpus replay behind a canary that must fail |
| valgrind | CI job, `R CMD check --use-valgrind` |
| `PROTECT` discipline | CI job, `rchk` |
| cross-package ABI consumption, table mode | CI job building `tools/zukomptest` |
| cross-package ABI consumption, archive mode | `tools/check-linking.sh` building `tools/zukomplink`, CI job |
| external decoder interop | `tools/check-interop.sh`, CI job |
| benchmarks | `bench/`, not part of check — phase 2 (stage 20); does not exist yet |

---

# Stages

## Stage 0 — Skeleton and CI

**Goal:** a package that installs, checks clean, and has somewhere to put tests.

**Do:** fill in `DESCRIPTION` (title, description, `Authors@R`, `License: MIT + file LICENSE`); `usethis::use_mit_license()`; `usethis::use_testthat(3)`; fix `R/zukomp-package.R` so the roxygen `@useDynLib zukomp, .registration = TRUE` block is well-formed and `NAMESPACE` is regenerated with the `useDynLib` directive; add `src/init.c` registering zero routines; add GitHub Actions `R-CMD-check` on {ubuntu, macos, windows} × {release, oldrel-1, devel}.

**Verify:**
```r
devtools::document(); devtools::check()   # 0 errors, 0 warnings, 0 notes
```
`grep useDynLib NAMESPACE` is non-empty. CI green on every `R-CMD-check.yaml` leg. (This was nine {OS × R version} cells when written; the shared workflow now runs four runner cells plus three CRAN-like containers — see CLAUDE.md.)

**Not this stage:** any codec, any C beyond `init.c`.

---

## Stage 1 — Vendor miniz

**Goal:** miniz compiles into the package, trimmed, with reproducible provenance.

**Do:** `src/vendor/miniz/{miniz.c,miniz.h,LICENSE}` from a pinned 3.x release; `tools/vendor/manifest.tsv` with repo, tag, commit, sha256, license, defines; `tools/vendor/fetch` and `tools/vendor/verify`; `src/Makevars` with the defines from design §12 (five as first written; seven today, two of them enabled by local patches); a temporary `.Call` returning the miniz version string.

**Verify:**
```r
devtools::check()                      # all three platforms via CI
komp_info()$vendored                   # the pinned version; the Stage 1
                                       # zu_miniz_version() scaffolding is gone
```
```sh
tools/vendor/verify                    # tree matches manifest sha256
nm -g src/zukomp.so | grep -c mz_zip   # 0
nm -g src/zukomp.so | grep -c tdefl_write_image  # 0
```
A first `test-abi.R` asserting no `mz_zip_*` / PNG symbol is present. This test is the guard against an upstream update silently re-adding archive code.

**Exit:** builds on Windows, macOS, Linux with no external library; `verify` is wired into CI.

---

## Stage 2 — Public header and core types

**Goal:** the ABI's vocabulary exists and is self-consistent, before any codec does.

**Do:** `inst/include/zukomp.h` with `zu_status`, `zu_codec`, `zu_flush`, `zu_buffer`, `zu_encoder_opts`, `zu_decoder_opts`, `zu_codec_info`, opaque `zu_encoder`/`zu_decoder`, guard `ZUKOMP_H`, `extern "C"` wrapper. `src/zu_status.c` with `zu_status_string()`.

**Verify:**
```sh
# header compiles standalone as C99 with no R, no miniz
printf '#include <zukomp.h>\nint main(void){return 0;}\n' > /tmp/h.c
cc -std=c99 -Wall -Wextra -Werror -Iinst/include -c /tmp/h.c -o /dev/null
```
```r
test_that("every status has a string", {
  # zukomp:::zu_all_status_strings() walks 0..ZU_ERR_INTERNAL
  expect_false(any(is.na(zukomp:::zu_all_status_strings())))
  expect_false(any(zukomp:::zu_all_status_strings() == "unknown"))
})
```
Plus a `test-abi.R` check that `inst/include/zukomp.h` contains no `miniz`, no `R.h`, no `Rinternals.h`, and no `SEXP` — a plain `grep` over the installed header.

---

## Stage 3 — Registry and the identity codec

**Goal:** the extensibility mechanism, exercised by the cheapest possible codec.

**Do:** `src/zu_registry.c` — a fixed-capacity table of `const zu_codec_vtable *`, `zu_register_codec()`, `zu_codec_lookup()`, `zu_codec_available()`, `zu_codec_get_info()`, `zu_codec_list()`. `src/codec_identity.c` — a pass-through vtable. `R/codecs.R` — `komp_codecs()`, `komp_codec_available()`.

**Verify:**
```r
test_that("identity is registered and described", {
  d <- komp_codecs()
  expect_true("identity" %in% d$id)
  expect_true(d$available[d$id == "identity"])
  expect_identical(d$source[d$id == "identity"], "zukomp")
})

test_that("unknown codecs are a clean error, not a crash", {
  expect_codec_error(komp_codec_available("nope"), "zukomp_unsupported_codec")
})

test_that("declared-but-absent codecs report unavailable", {
  expect_false(komp_codec_available("zstd"))
})
```
Run with `shuffle = TRUE`; add `setup-state.R`.

**Exit:** `komp_codecs()` is a real data frame with the columns from design §6. Adding a row requires touching no header.

---

## Stage 4 — Stream driver and limits

**Goal:** the core loop, the growing output buffer, and every security limit — all testable through `identity` before a single real codec exists.

**Do:** `src/zu_stream.c` — the drive loop over `zu_buffer` cursors, `zu_encoder_new/process/reset/free` and the decoder quartet dispatching through the vtable. `src/zu_buf.c` — `zu_grow`, `zu_add`, `zu_mul` with overflow checks. Limit enforcement (`max_output`, `max_ratio`) in the driver, **not** in codecs. The `zu_test_stream()` harness.

**Verify:**
```r
test_that("identity streams at every chunk boundary", {
  x <- new_payload("ascii", 10007L)   # deliberately prime-ish
  for (cin in c(1, 2, 3, 7, 31, 32, 4096)) {
    for (cout in c(1, 2, 3, 7, 31, 32, 4096)) {
      expect_chunked_roundtrip(x, "identity", cin, cout)
    }
  }
})

test_that("max_output is enforced by the driver", {
  expect_codec_error(
    zu_test_stream(new_payload("zeros", 4096), "identity", "decode", max_output = 100),
    "zukomp_output_limit"
  )
})

test_that("growth arithmetic refuses to overflow", {
  # zu_test_grow() asks the driver to grow a buffer past SIZE_MAX
  expect_codec_error(zukomp:::zu_test_grow(near_size_max = TRUE), "zukomp_memory_error")
})
```

**Exit:** the limit machinery is proven before any codec can be blamed for it. Every codec added later inherits it for free.

---

## Stage 5 — Interop fixture corpus *(off critical path)*

**Goal:** offline-generated, committed test vectors so interop testing never shells out during `R CMD check`.

**Do:** `tools/make-fixtures.R` producing the corpus listed under *Fixtures* above; `tests/testthat/fixtures/MANIFEST.tsv` with generator, version, codec, payload kind, n, file, sha256; `.Rbuildignore` the generator, **not** the fixtures.

**Verify:**
```sh
Rscript tools/make-fixtures.R --check   # regenerates to a temp dir, diffs against committed
```
```r
test_that("fixture manifest matches the files on disk", {
  m <- read.delim(test_path("fixtures", "MANIFEST.tsv"))
  for (i in seq_len(nrow(m))) {
    p <- test_path("fixtures", m$codec[i], m$file[i])
    expect_true(file.exists(p))
    expect_identical(unname(tools::md5sum(p)), m$md5[i])
  }
})
```
Fixtures are inert until Stage 6, which is why this stage can happen any time after Stage 0.

---

## Stage 6 — `deflate-raw` and `zlib`

**Goal:** the first real codecs, on the existing driver.

**Do:** `src/codec_deflate.c` — two vtables over miniz's streaming API, sharing an implementation and differing in the zlib-header flag. Level mapping and `[level_min, level_max, level_default]`. `bound()`.

**Verify:**
```r
test_that("round-trips the payload corpus at every level extreme", {
  for (codec in c("deflate-raw", "zlib")) {
    info <- komp_codecs()[komp_codecs()$id == codec, ]
    for (kind in payload_kinds()) {
      withr::local_seed(1L)
      x <- new_payload(kind, 8192L)
      for (lvl in c(info$level_min, info$level_default, info$level_max)) {
        expect_roundtrip(x, codec, lvl)
      }
    }
  }
})

test_that("decodes zlib and raw DEFLATE from external encoders", { ... fixtures ... })

test_that("streams correctly at pathological boundaries", {
  x <- new_payload("structured", 65537L)
  for (cin in c(1, 2, 3, 7, 31, 32, 4096)) expect_chunked_roundtrip(x, "zlib", cin, 1)
  for (cout in c(1, 2, 3, 7, 31, 32, 4096)) expect_chunked_roundtrip(x, "zlib", 1, cout)
})

test_that("zlib detects Adler-32 corruption", {
  z <- komp_compress(new_payload("ascii"), "zlib")
  z[length(z)] <- as.raw(bitwXor(as.integer(z[length(z)]), 0xff))
  expect_codec_error(komp_decompress(z, "zlib"), "zukomp_checksum_error")
})

test_that("truncation never reports success", {
  z <- komp_compress(new_payload("ascii", 4096L), "zlib")
  pos <- if (identical(Sys.getenv("ZUKOMP_SLOW_TESTS"), "true")) {
    seq_len(length(z) - 1L)
  } else {
    sort(unique(c(1:16, sample.int(length(z) - 1L, 32L))))
  }
  for (i in pos) expect_error(komp_decompress(z[seq_len(i)], "zlib"), class = "zukomp_error")
})
```

**Exit:** criteria 2, 3, 4, 5 and 6 from design §24 hold for two codecs.

---

## Stage 7 — gzip wrapper

**Goal:** RFC 1952, owned by this package, correct on real-world headers.

**Do:** `src/zu_gzip.c` — header parse (`FTEXT`, `FHCRC`, `FEXTRA`, `FNAME`, `FCOMMENT`), CRC-32 over the payload, ISIZE validation, deterministic encoder (`mtime = 0`, `OS = 255`, no name, no comment). Payload delegated to the Stage-6 DEFLATE implementation.

**Verify:**
```r
test_that("parses every optional header field", {
  for (f in c("plain", "fname", "fcomment", "fextra", "fhcrc", "all_flags")) {
    z <- readBin(test_path("fixtures", "gzip", paste0(f, ".gz")), "raw", file.size(...))
    expect_identical(komp_decompress(z, "gzip"), fixture_plaintext(f))
  }
})

test_that("ISIZE and CRC mismatches are distinct errors", {
  z <- komp_compress(new_payload("ascii", 1000L), "gzip")
  bad_crc <- z; bad_crc[length(z) - 7L] <- as.raw(0x00)
  expect_codec_error(komp_decompress(bad_crc, "gzip"), "zukomp_checksum_error")
  bad_isize <- z; bad_isize[length(z)] <- as.raw(0xff)
  expect_codec_error(komp_decompress(bad_isize, "gzip"), "zukomp_checksum_error")
})

test_that("gzip output is byte-deterministic", {
  x <- new_payload("ascii", 5000L)
  expect_identical(komp_compress(x, "gzip"), komp_compress(x, "gzip"))
})

test_that("a header truncated mid-FNAME errors", { ... })
```
Plus the truncation sweep from Stage 6, applied to gzip, with the header bytes covered exhaustively even on CRAN (they are few and they are where the bugs are).

**Exit:** external `gzip -d` accepts `zukomp` output (`tools/check-interop.sh` in CI).

---

## Stage 8 — Concatenated members and trailing bytes

**Goal:** the two behaviours that are cheap now and expensive to retrofit.

**Do:** decoder continues into a following gzip member; `src_pos` reports exact consumption; `ZU_DEC_REJECT_TRAILING`; `zukomp_trailing_bytes` condition.

**Verify:**
```r
test_that("concatenated gzip members concatenate payloads", {
  a <- komp_compress(charToRaw("hello "), "gzip")
  b <- komp_compress(charToRaw("world"), "gzip")
  expect_identical(komp_decompress(c(a, b), "gzip"), charToRaw("hello world"))
})

test_that("a member split across a chunk boundary still joins", {
  a <- komp_compress(charToRaw("hello "), "gzip")
  b <- komp_compress(charToRaw("world"), "gzip")
  for (cin in c(1, 3, 7, length(a) - 1L, length(a), length(a) + 1L)) {
    expect_identical(
      zu_test_stream(c(a, b), "gzip", "decode", in_chunk = cin, out_chunk = 4L),
      charToRaw("hello world")
    )
  }
})

test_that("junk after a zlib stream is rejected", {
  z <- c(komp_compress(new_payload("ascii"), "zlib"), as.raw(c(1, 2, 3)))
  expect_codec_error(komp_decompress(z, "zlib"), "zukomp_trailing_bytes")
})

test_that("a truncated second member does not silently succeed", {
  a <- komp_compress(charToRaw("hello "), "gzip")
  b <- komp_compress(charToRaw("world"), "gzip")
  expect_error(komp_decompress(c(a, head(b, -3L)), "gzip"), class = "zukomp_error")
})
```
That last test is the one that catches "we treated a partial member as end-of-stream".

---

## Stage 9 — R API and conditions

**Goal:** the user-facing surface, built on the same stream driver as everything else.

**Do:** `R/compress.R`, `R/decompress.R`, `R/conditions.R`, `R/info.R`. Whole-buffer functions drive the streaming engine — **no second code path**. Condition constructors carrying `codec`, `input_bytes`, `output_bytes`, `native_status`. `options(zukomp.max_output = 1024^3)` default. `komp_info()`.

**Verify:**
```r
test_that("whole-buffer and streaming agree exactly", {
  withr::local_seed(7L)
  x <- new_payload("random", 20000L)
  z <- komp_compress(x, "gzip")
  expect_identical(komp_decompress(z, "gzip"),
                   zu_test_stream(z, "gzip", "decode", in_chunk = 13L, out_chunk = 17L))
})

test_that("the default output cap is finite", {
  expect_true(is.finite(eval(formals(komp_decompress)$max_output)))
})

test_that("every condition class carries its metadata", {
  expect_codec_error(komp_decompress(as.raw(c(0x1f, 0x8b, 0x08)), "gzip"), "zukomp_truncated")
})

test_that("error messages are stable", {
  expect_snapshot(error = TRUE, komp_compress(raw(1), codec = "nope"))
  expect_snapshot(error = TRUE, komp_compress(raw(1), "gzip", level = 99))
  expect_snapshot(error = TRUE, komp_decompress(as.raw(1:4), "gzip"))
})

test_that("character input is rejected in v1", {
  expect_codec_error(komp_compress("text", "gzip"), "zukomp_error")
})
```

---

## Stage 10 — Auto-detection

**Goal:** `codec = "auto"` as a registry property, with the refusal to guess made explicit.

**Do:** `zu_sniff()` walking magic-first then predicate sniffers; `komp_detect()`; `zukomp_undetectable_codec`.

**Verify:**
```r
test_that("detects what has magic", {
  expect_identical(komp_detect(komp_compress(new_payload("ascii"), "gzip")), "gzip")
  expect_identical(komp_detect(komp_compress(new_payload("ascii"), "zlib")), "zlib")
})

test_that("refuses to guess headerless formats", {
  z <- komp_compress(new_payload("ascii"), "deflate-raw")
  expect_identical(komp_detect(z), NA_character_)
  expect_codec_error(komp_decompress(z, "auto"), "zukomp_undetectable_codec")
})

test_that("random bytes are not mistaken for zlib", {
  withr::local_seed(11L)
  hits <- vapply(1:2000, function(i) komp_detect(as.raw(sample.int(256L, 8L, TRUE) - 1L)),
                 character(1))
  expect_true(mean(!is.na(hits)) < 0.01)   # zlib's header predicate is weak by construction
})
```
That last test is the honest one: it documents the false-positive rate rather than pretending detection is exact.

---

## Stage 11 — C-callable ABI table *(off critical path)*

**Goal:** the downstream entry point, versioned.

**Do:** `zukomp_api_v1` struct with `abi_version` + `struct_size`; `zukomp_get_api(uint32_t requested)` returning `NULL` on mismatch; `R_RegisterCCallable` in `R_init_zukomp`; `R_useDynamicSymbols(dll, FALSE)`, `R_forceSymbols(dll, TRUE)`; `inst/include/zukomp-r.h` with the **lazy, cached** resolver from design §15.

**Verify:**
```sh
cc -std=c99 -Wall -Wextra -Werror -Iinst/include $(R RHOME)/include ... -c probe.c
```
```r
test_that("the API table is self-describing", {
  expect_identical(zukomp:::zu_abi_version(), 1L)
  expect_true(zukomp:::zu_api_struct_size() > 0L)
})

test_that("a future ABI request is refused, not guessed", {
  expect_null(zukomp:::zu_get_api(999L))
})
```

---

## Stage 12 — External registration and the consumer packages

**Goal:** prove extensibility instead of claiming it. **This is the stage that validates the whole design.**

**Do:** `tools/zukomptest/` — a minimal package with `Imports: zukomp`, `LinkingTo: zukomp`, an `importFrom(zukomp, komp_codecs)` in `NAMESPACE`, that (a) calls `komp_decompress`'s C path through the API table, and (b) **registers its own codec** — a trivial XOR-0x5A "cipher" codec at `ZU_CODEC_VENDOR_BASE` — in its `R_init_zukomptest`. `.Rbuildignore` it. CI job installs `zukomp`, then the consumer, then runs its tests.

**Verify:**
```r
# inside the consumer package's own tests
test_that("consumer sees zukomp's codecs", {
  expect_true("gzip" %in% zukomp::komp_codecs()$id)
})

test_that("an externally registered codec is a first-class citizen", {
  d <- zukomp::komp_codecs()
  expect_true("xor5a" %in% d$id)
  expect_identical(d$source[d$id == "xor5a"], "zukomptest")
  x <- as.raw(1:100)
  expect_identical(zukomp::komp_decompress(zukomp::komp_compress(x, "xor5a"), "xor5a"), x)
})

test_that("core limits apply to a third-party codec", {
  expect_error(
    zukomp::komp_decompress(zukomp::komp_compress(raw(10000), "xor5a"), "xor5a",
                            max_output = 10),
    class = "zukomp_output_limit"
  )
})
```
That third test is the payoff of putting limits in the driver: a codec nobody at `zukomp` reviewed still cannot bypass the output cap.

**Exit:** design §24 criteria 10 and 12 hold. The satellite-package plan (design §11) is now de-risked.

### Stage 12b — the archive consumer *(added after v1)*

**Why it was not here originally.** This stage was written when the table was the only way to consume zukomp from C, and design §15 listed `inst/lib/libzukomp.a` under *rejected alternatives*. `zuxlsx` is what changed that: `xlsxio` is written against miniz's ZIP reader and cannot be retargeted onto a byte-buffer registry, so the archive shipped, §15 grew a *Two consumption modes* section, and §24 gained criterion 15. The two modes have opposite dependency shapes, so one fixture says nothing about the other — hence a second package rather than a second test file.

**Do:** `tools/zukomplink/` — `LinkingTo: zukomp` and nothing else: no `Imports`, no `importFrom`, zukomp never loaded. Its own `configure`/`configure.win` resolve `system.file("lib", .Platform$r_arch, package = "zukomp")`, falling back to plain `lib`, and substitute the result into `src/Makevars.in`. That is `zuxlsx/configure`'s wiring on purpose — a real shipped file, not a hypothetical one, so copy from it when it changes. A fixture that hardcodes plain `lib` passes everywhere except the Windows leg, where the archive installs to `lib/x64`. `src/zip_consume.c` opens a ZIP by path, lists the central directory and streams a member out through the extraction iterator at a caller-chosen chunk size. `.Rbuildignore` it; `tools/check-linking.sh` drives the whole chain and `consumer.yaml` runs that.

**Verify:** `./tools/check-linking.sh`, whose steps each exist for a failure that nothing else catches:

```sh
# the fixture must link, not load -- if either grep matches, the
# "zukomp uninstalled" step below starts passing for the wrong reason
grep -qE '^(Imports|Depends):' tools/zukomplink/DESCRIPTION   && exit 1
grep -qE '^\s*(import|importFrom)\(' tools/zukomplink/NAMESPACE && exit 1

nm -u "$so" | grep -c 'mz_'   # 0: the archive is linked in, not left to the loader
```
```r
# chunk independence, the property zuxlsx actually needs
for (k in c(1, 2, 3, 7, 31, 64, 4096, 0))
  stopifnot(identical(zip_extract(zip, "text.txt", chunk = k), whole))

# mtime is a real timestamp, not m_padding -- the assertion no symbol table
# can make, and the only check that the archive was built -UMINIZ_NO_TIME
stopifnot(identical(unique(format(stamped, "%Y-%m")), "2026-09"))

# and the strongest statement of the whole stage: with zukomp moved out of
# the library path entirely, the consumer still reads archives
```

**Three findings from building it**, each now a comment in the script:

- **`R_LIBS` only prepends.** The "works with zukomp uninstalled" step passed while proving nothing on its first run, because a zukomp in the developer's *user* library still resolved after the installed one was moved aside. That is the normal state of any machine that has run `devtools::install()`, and CI — which has no user library — would never have caught it. Hence `R_LIBS_USER='-'`.
- **The macOS trap lands differently here than in `zuxml`.** An empty `PKG_LIBS` still *links* under `-undefined dynamic_lookup`. In `zuxml` the missing symbols were Expat's, the system Expat was already in the process, and its fixture built, loaded, parsed and passed every behavioural assertion against the wrong library. miniz is not a system library, so here it stops at `dlopen`. The `nm -u` audit is kept for the one regression it still catches alone: `zukomp.so` widened to export `mz_zip_*`, with the fixture silently resolving against that instead of the archive.
- **The fixture's ZIP is committed, not built at test time.** Its DEFLATE streams and CRC-32s come from zukomp's own codecs via `tools/make-link-fixture.R`, so the round trip spans both halves of the package — but a fixture calling `komp_compress()` during the run could not survive the zukomp-absent step. `--check` regenerates and refuses to differ.

**Exit:** design §24 criterion 15 holds, and criterion 14 is scoped to `zukomp.so` (see the amendment there).

---

## Stage 13 — Memory-safety hardening

**Goal:** close the longjmp and interrupt holes before fuzzing finds them the hard way.

**Do:** audit every `.Call` entry against design §13: no `Rf_error()` inside the codec loop; growing buffers on `R_alloc` with `vmaxget`/`vmaxset` or owned by an external pointer with `R_RegisterCFinalizerEx(..., TRUE)`; `R_CheckUserInterrupt()` in the whole-buffer loop, placed where it cannot strand an allocation.

**Verify:**
```sh
R CMD check --use-valgrind          # no definitely-lost, no indirectly-lost
```
CI jobs: the r-actions `valgrind.yml` for the line above, `sanitizers.yml` for ASan and UBSan (R-hub containers, `asan: true`), and `rchk` clean.
```r
test_that("an error mid-decompression does not leak", {
  skip_if_no_slow_tests()
  before <- gc(reset = TRUE)
  for (i in 1:2000) {
    try(komp_decompress(corrupt_stream(), "gzip", max_output = 1024), silent = TRUE)
  }
  expect_lt(gc()[2, 2] - before[2, 2], 50)   # MB drift
})

test_that("decompression is interruptible", {
  skip_on_cran()
  # setTimeLimit + a large bomb under a generous max_output
})
```

---

## Stage 14 — Fuzzing and sanitizer CI

**Goal:** continuous coverage of the parsers.

**Do:** `fuzz/` (Rbuildignored) with libFuzzer targets against the raw ABI, no R involved: `fuzz_decode_raw`, `fuzz_decode_zlib`, `fuzz_decode_gzip`, `fuzz_gzip_header`, `fuzz_sniff`, `fuzz_stream_boundaries` (input split driven by fuzzer bytes). Seed corpus from `tests/testthat/fixtures/` plus minimised crashers. CI: 60-second smoke run per target on PRs, longer nightly.

**Verify:** all targets build under `-fsanitize=fuzzer,address,undefined`; the smoke run is clean; any crasher is minimised, committed to `fuzz/corpus/regressions/`, and gains a testthat regression test.

---

## Stage 15 — `zuhttp` integration spike

**Goal:** the actual reason the package exists.

**Do:** in `zuhttp`: `Imports: zukomp` + `LinkingTo: zukomp` + an `importFrom`; `Accept-Encoding` **built from `zu_codec_list()`**, not hardcoded; response body decode through `zu_decoder_process()` into the existing sink; `deflate` → zlib with the documented raw retry; `max_decompressed_bytes`/`max_decompression_ratio` wired to `zu_decoder_opts`; chained decoding for `Content-Encoding: gzip, br`.

**Verify:**
```r
test_that("Accept-Encoding follows zukomp's registry", {
  expect_match(zuhttp:::default_accept_encoding(), "gzip")
  expect_false(grepl("br", zuhttp:::default_accept_encoding()))   # until zukomp.brotli exists
})
```
Plus: a gzip response decoded incrementally with no whole-body buffering (assert peak allocation), a `deflate` response in both zlib and raw flavours, a decompression bomb stopped by `zuhttp`'s configured limits, and `grep -r miniz` over `zuhttp/src` returning nothing.

**Exit:** the zukomp half of design §16, proven through the published C ABI in `tools/zukomptest`. Design §24 criterion 11 is deferred beyond 0.1.0 ([#32](https://github.com/pedrobtz/zukomp/issues/32)): only another repository can close it. (As first written this line read "criteria 11 and 14"; criterion 14 is now scoped to `zukomp.so` and is closed by `test-abi.R`, not here.)

> **Status at v1: partially met, and honestly so.** When this note was
> first written (2026-09-08) it called `zuhttp` "an empty skeleton — no
> commits". It had no client yet, but it was not empty: its first commit, on
> 2026-09-07, already carried a design whose D-7 links system zlib and does
> not vendor miniz. Its 0.1.0 client merged on 2026-09-10, and its
> `zu_inflate.c` implements the `deflate` zlib-or-raw decision and both
> decompression limits on zlib directly, so the half of this stage that
> lives in `zuhttp` is not planned there. Its C core also defines `zu_buffer`
> and `ZU_OK`, which collide with `zukomp.h`
> ([pedrobtz/zuhttp#15](https://github.com/pedrobtz/zuhttp/issues/15)). The half that
> concerns `zukomp` was done instead, in `tools/zukomptest`, which
> exercises all four of design §16's contract points through the published C
> ABI: `Accept-Encoding` derived from `zu_codec_list()`, content-coding
> tokens resolved through the registry, right-to-left chained decoding, the
> `deflate` → zlib-with-raw-retry policy (retrying only on invalid data,
> never on a limit), and client limits mapped onto `zu_decoder_opts`.
> The consumer's own sources are grepped for miniz vocabulary and contain
> none. Criterion 11 — *`zuhttp` decodes incrementally* — is met in shape
> but not in fact: the consumer decodes 5 MB through a reused 4 KiB sink,
> proving `zukomp` supports it. Two limits on that proof: the compressed body
> is held whole in memory before it is fed in chunks, and the Verify block's
> "assert peak allocation" is not asserted — the test checks the output byte
> count. Only a real client can close the criterion, and none is planned, so
> it is deferred (#32).
>
> **Amended after v1 (Stage 12b).** The "grep for miniz returns nothing"
> check — §16's last line and this stage's Verify block; it was never part
> of criterion 14's text — is a statement about a **table**-mode consumer, which
> is what `tools/zukomptest` is and an HTTP client would be. It is deliberately false of
> `tools/zukomplink`, whose whole purpose is to include `<miniz.h>` and link
> the ZIP reader — and of `zuxlsx`, which does the same. Do not "fix"
> that grep to cover both fixtures; the two modes are what §15 now calls
> them, and the criterion itself has been scoped to `zukomp.so`.

---

## Stage 16 — Release 0.1.0

**Goal:** a first CRAN release that claims no more than is tested, in the order the family needs. `zuxlsx` has `LinkingTo: zukomp, zuxml`, and CRAN ignores `Remotes:`, so its `.agents/release-checklist.md` fixes the order: `zuxml` and `zukomp` are accepted first, then `zuxlsx`.

Tracked as [#38](https://github.com/pedrobtz/zukomp/issues/38).

**Do**, and the exit criteria:

- [x] The decisions in [#33](https://github.com/pedrobtz/zukomp/issues/33) are recorded in the design (§9, §15, §22) and applied: whether `zu_register_codec()` and `zu_codec_vtable` are inside the 0.1.0 ABI promise, and whether `komp_codecs()` shows declared-but-unavailable rows. The table is append-only, so leaving a function out now costs nothing later, while taking one out after release needs ABI 2.
- [x] [#34](https://github.com/pedrobtz/zukomp/issues/34): `zukomp.so` hides vendored symbols with `$(C_VISIBILITY)`, and `test-abi.R` asserts that `R_init_zukomp` is its only export.
- [x] [#39](https://github.com/pedrobtz/zukomp/issues/39): the stale text outside the plan documents is corrected, since `README.md`, `cran-comments.md`, the installed `zukomp-r.h` and the R sources all reach CRAN or a consumer.
- [x] External check results are recorded in `cran-comments.md`. The win-builder and macbuilder runs were replaced by the matching GitHub Actions legs (see CLAUDE.md, *CI stands in for win-builder and macbuilder*).
- [ ] Tagged on the submitted commit, with a GitHub release carrying `NEWS.md`'s 0.1.0 section. The portfolio tags with the bare version, so the tag is `0.1.0`, on `51c3717`, not `v0.1.0`. *Pending as of 2026-10-16:* `gh release create 0.1.0 --target 51c3717`.
- [x] Submitted to CRAN **before** `zuxlsx` 0.1.0, whose `Remotes:` removal depends on zukomp and zuxml both being accepted.

**Verify:**
```sh
Rscript -e 'devtools::check(cran = TRUE)'        # 0 errors, 0 warnings, 0 notes
R CMD build . && R CMD check --as-cran zukomp_0.1.0.tar.gz
                                                 # only the "New submission" NOTE
git tag --list v0.1.0                            # non-empty, and on the submitted commit
```
Plus: every workflow green on the tagged commit — `R-CMD-check.yaml` (runners and containers), `native-checks.yaml`, `consumer.yaml`, `fuzz.yaml`, `abi.yaml`, `vendor.yaml`.

**After:** `main` moves to `0.1.0.9000`, so a consumer can test a version instead of probing for files ([#35](https://github.com/pedrobtz/zukomp/issues/35)).

*Progress 2026-09-24:* the three code gates are done — #33 recorded as design §22 decision 17 (registration experimental, reserved rows kept, message corrected), #34 with the audits moved to the full symbol table and mutation-checked, and #39. #35's `zuxlsx` job is in `consumer.yaml`; its `.9000` half follows the tag. What remains is external: the win-builder and macbuilder results (placeholders in `cran-comments.md`), the tag, and the submission.

**Exit:** zukomp 0.1.0 is on CRAN and the tracking issue #14 closes. Criterion 11 is not an exit criterion of this stage (#32).

**Status:** done except the tag and GitHub release above. CRAN asked for every miniz author in `Authors@R` (b4a6a48); the resubmission was published on 2026-10-16, and `main` moved to `0.1.0.9000` the same day (#35). The next release is 0.2.0 ([#52](https://github.com/pedrobtz/zukomp/issues/52)).

---

## Phase 2 (post-v1)

Renumbered by one on 2026-09-22, when Stage 16 became the release. Anything that still says "Stage 16" for the R streaming API means stage 17.

| stage | goal | verification |
|---|---|---|
| 17 | R streaming API (`komp_stream_new/write/finish`) over external pointers with finalizers | the Stage-4/6 chunk sweeps re-run through the R API instead of `zu_test_stream()`; finalizer runs under `gc()` |
| 18 | file helpers, streaming internally | round-trip 100 MiB with bounded peak memory (`skip_on_cran`) |
| 19 | `komp_compress_text(x, encoding = "UTF-8")` | explicit encoding tests incl. latin1 → UTF-8 |
| 20 | benchmark vignette vs `memCompress()` and system zlib | `bench/`, not part of check |

## Phase 3

| stage | goal | verification |
|---|---|---|
| 21 | `zukomp.brotli` — first real satellite; `br` for an HTTP client, and the natural point to revisit #32 with `zuhttp` | Stage-12 tests re-run against a real codec; `Accept-Encoding` gains `br` with no client change |
| ~~22~~ | ~~`zukomp.zstd`~~ | **Withdrawn 2026-10-21 (#55):** zstd ships in the core instead (design §11, decision 18). The dictionary API design it carried is still open, and is now core work. |
| ~~23~~ | ~~`zukomp.lz4`~~, ~~`zukomp.snappy`~~ | **LZ4 withdrawn 2026-10-21 (#55):** `lz4-frame` and `lz4-block` ship in the core. **Snappy withdrawn 2026-12-02 (#173):** a maintained C implementation (carquet's) removed the C++ reason, and `snappy-raw` and `snappy-frame` ship in the core too (design §11, decision 35). Brotli (stage 21) is the one satellite left. |

**What #55 did instead of stages 22 and 23**, verified the way a stage is: zstd 1.5.7 and lz4 1.10.0 vendored and pinned in `tools/vendor/manifest.tsv` (`tools/vendor/verify` clean); `zstd` (17), `lz4-frame` (18) and `lz4-block` (19) registered from `zu_int_register_builtin_codecs()`; `test-zstd.R`, `test-lz4.R`, `test-frames.R` and `test-expected-size.R` (round trips, one-byte chunk sweeps, CLI-made fixtures, checksum corruption, truncation at every position, lying size fields, bombs against `max_output` and `max_ratio`); `test-abi.R` still finding `R_init_zukomp` alone and no `abort`/stdio symbol; three new fuzz targets; and `tools/zukomptest/tests/testthat/test-builtin-codecs.R` driving all three through `zukomp_get_api()` with the limits binding.

Each satellite is its own repository, its own `manifest.tsv`, its own fuzz targets, and reuses this testing strategy wholesale — which is the point of putting the strategy in the core.

---

## v0.3.0 ([#171](https://github.com/pedrobtz/zukomp/issues/171))

Post-release work planned for the next minor release; #171 holds the pull-request plan and the release checklist. Items, not stages: each is one pull request at the `full` tier.

- **A. The ZIP writer in `libzukomp.a`** ([#174](https://github.com/pedrobtz/zukomp/issues/174), design decision 34). `mz_zip_writer_*` in the archive only, with `MINIZ_NO_CLOCK`. *Done.*
- **B. The codecs in `libzukomp.a`, and Snappy in the core** ([#173](https://github.com/pedrobtz/zukomp/issues/173), design decisions 35 and 36). **CI:** full -- a vendored library, a second compilation of the whole core, and a new installed C surface.
  - Snappy: carquet v0.9.0 vendored (`tools/vendor/manifest.tsv`, two patches), `snappy-raw` (21) and `snappy-frame` (20) built in. **Tests:** `test-snappy.R` -- Google's vectors and `baddata` files (oracle: Google's test data), python-snappy fixtures at several chunkings (oracle: reference encoder), round trips and chunk sweeps (oracle: the input), every limit at `limit - 1`, `limit`, `limit + 1`; `fuzz_decode_snappy_raw` and `fuzz_decode_snappy_frame` (oracle: `fuzz/fuzz_snappy_ref.h`, an independent decoder).
  - The archive: `const zukomp_api_v1 *zukomp_static_api(void)` in `zukomp.h`, every built-in codec, a const registry, no writable global, vendored symbols renamed `zukompv_`. **Tests:** `test-linking.R` (the accessor is defined; every global name prefixed; no `.data`/`.bss`; no R, stdio, `abort`, `exit` or RNG undefined), `tools/zukomplink`'s `test-static-table.R` (every fixture and codec through the static table, LinkingTo only, and again with zukomp uninstalled), `tools/check-static-differential.R` (identical bytes by either route), `make -C ctest static-asan` (the archive's objects under ASan and UBSan, no R).
  - **First full run (ed35626), five findings, fixed on the branch:** the prefix audit read toolchain names as vendored ones (mingw's `.refptr.<name>`, ASan's `__odr_asan_gen_<name>` and section bounds); it now reads through to the carried name, and a unit test holds it to failing on an unprefixed one. GCC's `-Wtype-limits` on a `SIZE_MAX` test that is dead where `size_t` has 32 bits or more, now behind `#if`. `-fanalyzer`'s NULL `p` in the varint reader, unreachable (the driver refuses a NULL input with a size) and now stated in the code. The analyzer's zstd and lz4 findings under `src/archive/../vendor/` are the vendored code `src/vendor` already excluded, reached through the wrappers: `native-checks.yaml` excludes that prefix too.
  - **Exit:** the above green on Linux, macOS and Windows (`consumer.yaml`, `platforms.yaml`), `tools/vendor/verify` clean, `devtools::check()` 0/0/0, the archive's size recorded (design §15).
- **C. The remaining sub-issues of #171**, not yet scheduled.
- **E. Merge zuarchive into zukomp** ([#208](https://github.com/pedrobtz/zukomp/issues/208), design decision 37; the merge plan's stages A1 to A3). **CI:** full -- new compiled code in the shared object and in `libzukomp.a`, and miniz's ZIP layer linked into `zukomp.so`.
  - zuarchive 0.1.0 (`756425b`) merged with its history, its commit messages' bare `#N` rewritten `zuarchive#N`. Its design is the appendix `design-zuarchive.md`, with a section map; its roadmap is `roadmap-zuarchive.md`.
  - `archive_*()` exported by zukomp; `zuarchive.h` and `zuarchive-r.h` in `inst/include`; the archive layer (`src/zuar/`) compiled once into `zukomp.so` and `libzukomp.a`; `zuarchive_get_api` registered under `"zukomp"`. `ZUKOMP_ABI_VERSION` and `ZUARCHIVE_ABI_VERSION` stay 1.
  - **Tests:** zuarchive's suites, moved (`test-archive-*.R` and the rest; oracles: Go's `archive/zip` and `archive/tar` corpora, Python's `zipfile` and `olefile`, golden digests). `zip::` comparisons in CI-only `test-ci-zip.R`, run by `native-checks.yaml`'s `oracles` job with `unzip`, `bsdtar` and `olefile` required. `ctest/zuar` plain and under ASan and UBSan. `tools/zukomptest`'s `test-archive-route.R` (the registered route from another package against `archive_read()`; seen failing on corrupted bytes). `tools/zuarchivelink` through `tools/check-linking.sh` (`zuarchive_static_api()` with `LinkingTo` alone and `libzukomp.a` alone), and `tools/zukomplink` linking no archive-layer object. Fuzzing of the ZIP, CFB and tar readers in `fuzz.yaml`, alloc-failure and mutation jobs for the archive layer, and `revdep.yaml` building zuarrow, zunpy and zuxlsx.
  - **Exit:** test counts per file equal to the two packages' sums, or each difference explained; `devtools::check()` 0/0/0; load time within "+10% or 1 ms, whichever is larger" and installed size within +3 MB, both recorded in decision 37; every `done` row of zuarchive's `.agents/assurance.md` still `done` here.
- **F. Retire zuarchive** ([#209](https://github.com/pedrobtz/zukomp/issues/209), the merge plan's stage A4). **CI:** none -- nothing in this repository changes. After E merges: close zuarchive#28 as a duplicate of #180, transfer zuarchive's other open issues here (label `from:zuarchive`), close zuarchive#1 and #14 as merged, point its readme here, remove it from r-universe's `packages.json`, archive the repository and close its First releases card. Then 0.3.0's review runs again (`pkg-critical-review` on the diff since the 0.2.0 tag).
- **D. Release v0.3.0**, after E and F.

---

## Definition of done, every stage

1. `devtools::document()` and `devtools::check()`: 0 errors, 0 warnings, 0 notes.
2. `devtools::test(shuffle = TRUE)` green.
3. CI green on every `R-CMD-check.yaml` leg — four {OS × R version} runner cells plus the three CRAN-like containers.
4. New public surface has roxygen docs with runnable examples.
5. `tools/vendor/verify` clean if anything under `src/vendor/` moved.
6. The stage's own verification block above passes.
7. Full CRAN test suite still under 60 seconds.

---

## Review 2026-09-22

A read-only review of the package against this roadmap and the design, after Stage 12b. The stage text above has been corrected where it had gone stale; this section records what the plan itself got wrong, so the next one does not.

### What should have been done differently

- **Sixteen stages in one pull request is no gating at all.** Stages 0–15 landed together as PR #1 (`3d09a7c`, 20,226 lines, 2026-09-08), a day after the initial commit. CI did run on it — some fifty workflow runs on its `develop` branch, the first of them red, the last green — so it was gated once, as a whole, and never stage by stage. The stage issues (#15–#29) were recorded retroactively on 2026-09-22. "Not done until its verification block runs clean" was never applied between stages. Five milestones, each a pull request with CI green, would have gated; `zucrypt`'s "one PR per roadmap stage" rule is the family's correction.
- **The malformed-DEFLATE corpus and a differential oracle belonged with the first decoder, in Stage 6.** The match-distance bug returned uninitialised heap — a previous stream's plaintext included — so criterion 5 was false of the v1 that shipped. Stage 14's ASan/UBSan fuzzing cannot see an uninitialised read, and `test-corruption.R` counted it as an acceptable `decoded_differently`. zlib rejects all three streams, so decoding each fuzz input with both would have found it at once ([#36](https://github.com/pedrobtz/zukomp/issues/36)).
- **"The canary must fail" should have been a Stage 14 exit criterion.** The sanitizer jobs built uninstrumented and passed for a long time. Today the MSan job runs a canary that must fail before it trusts the replay; the ASan/UBSan job checks with `nm` that instrumentation reached the installed `.so`, which proves the flags arrived but not that a finding would fail the job.
- **The archive shipped without a version bump or a reverse-dependency job.** `Version` stayed 0.1.0 through adding `libzukomp.a` and through moving it under `lib${R_ARCH}`, and the move broke `zuxlsx` on Windows on 2026-09-19. Because the version says nothing, `zuxlsx/configure` probes for the file ([#35](https://github.com/pedrobtz/zukomp/issues/35)).
- **Registry generality ran ahead of any consumer.** Vendor ids, third-party registration, declared-but-unavailable rows and the vtable's prefix rules have no user; `zuxlsx` takes only the ZIP reader. Two of the four defects in the 2026-09-14 audit (`review.md`, removed after it was retired; last present at `fa8c161`) lived in that code. The table is append-only, so publishing it later would have cost nothing ([#33](https://github.com/pedrobtz/zukomp/issues/33)).
- **An acceptance criterion depended on another repository.** Criterion 11 could only be closed by `zuhttp`, whose D-7 had rejected the dependency on 2026-09-07, a day before zukomp v1. A criterion must be closable by work in the repository that owns it; this one is deferred ([#32](https://github.com/pedrobtz/zukomp/issues/32)).

### Recommended 0.1.0 scope

- **R API:** the six exported functions as they are. No file, connection or text helpers — `charToRaw()`, `readBin()` and `writeBin()` cover them until phase 2's streaming API. Whether `komp_codecs()` lists codecs with no implementation is decided in #33.
- **C ABI:** discovery, the encoder and decoder quartets, the one-shot trio, `status_string` and `abi`. Whether `zu_register_codec()` and `zu_codec_vtable` are inside the 0.1.0 promise is decided in #33, before the tag.
- **Archive:** keep it. It is the only surface the family actually consumes, and design §1 now records it as the exception to the ZIP non-goal.
- **Symbols:** `zukomp.so` exports only `R_init_zukomp` (#34).
- **Out of scope:** criterion 11 (#32), satellite codecs, benchmarks.

### Open issues against the release

| issue | gates v0.1.0? | why |
|---|---|---|
| [#32](https://github.com/pedrobtz/zukomp/issues/32) first table-mode consumer | no | only another repository can close it; `zuhttp` links system zlib (D-7) |
| [#33](https://github.com/pedrobtz/zukomp/issues/33) registration surface and phantom rows | **yes**, as a decision | removing an ABI function after release needs ABI 2; adding one later is free |
| [#34](https://github.com/pedrobtz/zukomp/issues/34) hide vendored symbols | **yes** | table mode needs no exported symbol, and `test-acceptance.R` currently *requires* `tinfl_decompress` to be exported |
| [#35](https://github.com/pedrobtz/zukomp/issues/35) zuxlsx revdep job, `.9000` version | no — the job is wanted before, the version bump comes after the tag | `zuxlsx` tracks `@main`, so the job guards it between releases; CRAN is unaffected |
| [#36](https://github.com/pedrobtz/zukomp/issues/36) differential fuzz target | no | hardening; the known malformations are already in the committed corpus and the MSan replay |
| [#37](https://github.com/pedrobtz/zukomp/issues/37) hostile-input coverage for the ZIP reader | no | no known defect, but nothing in zukomp feeds the shipped reader a hostile archive; settle it before a second archive consumer |
| [#38](https://github.com/pedrobtz/zukomp/issues/38) Stage 16 | — | this is the release |
| [#39](https://github.com/pedrobtz/zukomp/issues/39) stale docs outside the plan documents | **yes** | `README.md`, `cran-comments.md` and the installed `zukomp-r.h` reach CRAN or a consumer as written |
| [#12](https://github.com/pedrobtz/zukomp/issues/12) arch, alloc-failure, analyzers workflows | no | weekly jobs; until they land, design §21's 32-bit and big-endian claim stays marked unverified |
