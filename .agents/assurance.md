# Assurance

How this package meets `.claude/shared/assurance.md`. CI checks this
file (r-actions `assurance.yml`), so keep the headings and table
columns as they are.

- **Statuses:** a cell is a fact, `gap #<issue>` or `n/a: <reason>`.
- **Written from the code** on 2026-11-10, by reading each test's
  assertion, not the design's promises. Where a row says a test carries
  an oracle, that test compares against something that knows the answer.

## Kinds

`compiled` `untrusted-input` `spec` `lifecycle` `emits`

Evidence, kept free of code spans because this section's are read as
kinds:

- compiled: src/, with miniz, zstd, lz4 and carquet's Snappy vendored;
  libzukomp.a compiles the core a second time (#173).
- untrusted-input: every decoder takes compressed bytes the package did
  not produce, and libzukomp.a ships miniz's ZIP reader to consumers.
- spec: RFC 1950, 1951 and 1952, RFC 8878 (zstd), the LZ4 frame and
  block formats, Snappy's block and framing formats.
- lifecycle: the C ABI's zu_encoder and zu_decoder handles outlive the
  call that made them; consumers such as zuarrow hold them across calls.
  Their lifecycle after an error, the end and a finish is design 9's,
  decision 28. No R-visible object outlives a .Call today (phase 2 adds
  them).
- emits: every encoder writes bytes that gzip, zlib, zstd, lz4 and
  Snappy readers consume, and libzukomp.a ships miniz's ZIP writer, whose
  archives any ZIP reader consumes (#174).

## Required checks

`Where` names the workflow file under `.github/workflows/` that runs the
check. `(own)` marks a workflow of the package's own rather than a call
to r-actions.

<!-- markdownlint-disable MD013 -->
| Check         | Status | Where                                                                                     |
| ------------- | ------ | ----------------------------------------------------------------------------------------- |
| sanitizers    | done   | native-checks.yaml                                                                        |
| valgrind      | done   | native-checks.yaml                                                                        |
| rchk          | done   | native-checks.yaml                                                                        |
| gctorture     | done   | native-checks.yaml                                                                        |
| analyzers     | done   | native-checks.yaml (GCC -fanalyzer over src/*.c; src/vendor reported, not gated)          |
| alloc-failure | done   | alloc-failure.yaml (tools/alloc/exercise.R: every codec, whole and streamed; results and sinks checked) |
| mutation      | done   | mutation.yaml (Mull over src/zu_*.c and src/codec_*.c against ctest/zkt_ctest; read, not gated) |
| fuzz          | done   | fuzz.yaml (own): libFuzzer, MSan behind a canary, ASan replay; every target has an oracle (fuzz/README.md) |
| fuzz-reach    | done   | fuzz.yaml (own), `reach` job: fuzz/reach.sh, per-file gap lists, floors in fuzz/reach-floor.tsv |
<!-- markdownlint-enable MD013 -->

## Boundaries

One row per boundary the package crosses, in each direction. An oracle
knows the answer:

- a conformance suite or test vectors;
- a reference implementation;
- a round trip;
- equivalent inputs compared;
- the bytes the other side received.

<!-- markdownlint-disable MD013 -->
| Boundary                              | Oracle                                                                                                   | Carried by                                                   |
| ------------------------------------- | -------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------ |
| deflate-raw, decode                   | Python zlib's streams decode to the known payload                                                        | tests/testthat/test-interop.R, test-acceptance.R             |
| deflate-raw, decode                   | RFC 1951 vectors built field by field, each paired with a control, with a declared outcome               | tests/testthat/test-malformed.R (fixtures/malformed/)        |
| deflate-raw, encode                   | Python zlib (wbits=-15, run to eof with no byte unused) reads zukomp's output at levels 0, 1, 6, 9 and streamed with sync flushes back to the input | tools/check-interop.sh (vendor.yaml)                         |
| zlib, decode                          | Python zlib and R `memCompress()` streams decode to the known payload, also at 1-byte chunks             | tests/testthat/test-interop.R                                |
| deflate-raw, zlib, gzip, decode       | system zlib agrees on accept or refuse and on every byte; a refusal delivers only a prefix of zlib's output; both FINISH orders agree | fuzz/fuzz_decode_raw.c, _zlib.c, _gzip.c (fuzz.yaml)          |
| zlib, encode                          | R `memDecompress()` and Python zlib read zukomp's output back to the input                               | tests/testthat/test-interop.R, tools/check-interop.sh (vendor.yaml) |
| gzip, decode                          | gzip(1) and hand-built Python members, every optional header field, decode to the known payload          | tests/testthat/test-gzip.R, test-acceptance.R                |
| gzip, encode                          | `gzip -d` and Python `gzip` read zukomp's output back to the input                                       | tools/check-interop.sh (vendor.yaml)                         |
| gzip member stream                    | an external two-member file decodes as the concatenation, at every chunk size                            | tests/testthat/test-members.R                                |
| gzip header parser                    | hand-built headers with each of FEXTRA, FNAME, FCOMMENT, FHCRC, split at every byte                      | tests/testthat/test-gzip.R                                   |
| gzip header parser                    | an independent whole-buffer reading of RFC 1952 2.3 agrees on outcome and header length               | fuzz/fuzz_gzip_header.c (fuzz.yaml)                          |
| zstd, decode                          | zstd(1) frames (multi-frame, no checksum, streamed, levels -5 to 19) decode to the known payload         | tests/testthat/test-acceptance.R, test-frames.R              |
| zstd, decode                          | libzstd's one-shot ZSTD_decompressDCtx() agrees on verdict and bytes, so the prober and stall rules are checked against code that does not stream | fuzz/fuzz_decode_zstd.c (fuzz.yaml) |
| zstd, encode                          | `zstd -d` reads zukomp's whole and streamed frames back to the input                                     | tools/check-interop.sh (vendor.yaml)                         |
| lz4-frame, decode                     | lz4(1) frames (linked, block CRC, content size, multi-frame) decode to the known payload                 | tests/testthat/test-acceptance.R, test-lz4.R                 |
| lz4-frame, decode                     | liblz4's frame decoder, given the whole input, agrees on verdict and bytes                          | fuzz/fuzz_decode_lz4_frame.c (fuzz.yaml)                     |
| lz4-frame, encode                     | `lz4 -d` reads zukomp's whole and streamed frames back to the input                                      | tools/check-interop.sh (vendor.yaml)                         |
| lz4-block, decode                     | hand-built blocks from the LZ4 block format decode to the declared bytes                                 | tests/testthat/test-lz4.R                                    |
| lz4-block, decode                     | LZ4_decompress_safe() at the exact decoded size, where liblz4 applies the end-of-block rules (#93)     | fuzz/fuzz_decode_lz4_block.c (fuzz.yaml)                     |
| lz4-block, decode                     | python-lz4 blocks (its own liblz4; default, fast, HC) decode to the known payload, told and not told the size, at every chunk size | tests/testthat/test-interop.R, test-acceptance.R             |
| lz4-block, encode                     | python-lz4's `lz4.block`, and a decoder written from the LZ4 block format that also checks its end-of-block rules, read zukomp's whole and streamed blocks back to the input | tools/check-interop.sh (vendor.yaml)                         |
| identity, both                        | round trip, output byte-identical to input                                                               | tests/testthat/test-stream.R                                 |
| every codec, encode                   | zukomp and the codec's reference (system zlib, libzstd, liblz4, fuzz_snappy_ref.h) decode zukomp's output back, at fuzzer-chosen levels, chunkings and flushes; the output fits zu_compress_bound() | fuzz/fuzz_roundtrip.c (fuzz.yaml) |
| every codec, chunked against whole    | encode then decode at in/out chunk sizes 1, 2, 3, 7, 31, 32, 4096 gives the input back                   | tests/testthat/helper-expect.R `expect_chunked_roundtrip()`, its callers |
| every codec, split against whole      | a decode split at fuzzer-chosen sizes, in both FINISH orders, gives the whole-buffer verdict and bytes; so do max_output and expected_size at the decoded size. All nine codecs, both Snappy codecs since #189 (snappy-raw and lz4-block gather the split block) | fuzz/fuzz_stream_boundaries.c (fuzz.yaml) |
| every codec, chunked against whole    | the same at a `max_output` or `expected_size` of the decoded size and one either side, at every chunking | tests/testthat/test-limit-edges.R                            |
| detection (`komp_detect`, `zu_sniff`) | each codec's output, and every external fixture, is detected as its codec; headerless codecs never are   | tests/testthat/test-detect.R, test-frames.R                  |
| detection (`zu_sniff`)                | the documented magic numbers of RFC 8878, the LZ4 frame format, RFC 1952 and RFC 1950, written from the specifications | fuzz/fuzz_sniff.c (fuzz.yaml) |
| snappy-raw, decode                    | Google's hand-built vectors and its `baddata` blocks (google/snappy 1.2.2 test data); python-snappy blocks decode to the known payload | tests/testthat/test-snappy.R, test-acceptance.R |
| snappy-raw, decode                    | a block interpreter written from format_description.txt alone agrees on verdict and bytes | fuzz/fuzz_decode_snappy_raw.c, fuzz/fuzz_snappy_ref.h (fuzz.yaml) |
| snappy-frame, decode                  | python-snappy's framed streams decode to the known payload at every chunking; hand-built chunks follow framing_format.txt (stream identifier, skippable and reserved chunks, masked CRC-32C) | tests/testthat/test-snappy.R, test-acceptance.R |
| snappy-frame, decode                  | a chunk walker with a bitwise CRC-32C, written from framing_format.txt alone, agrees on verdict and every byte delivered before a refusal | fuzz/fuzz_decode_snappy_frame.c, fuzz/fuzz_snappy_ref.h (fuzz.yaml) |
| snappy-frame and snappy-raw, encode   | the decoders written from Google's format descriptions read zukomp's output back, at fuzzer-chosen chunkings and flushes; it fits zu_compress_bound() | fuzz/fuzz_roundtrip.c, fuzz/fuzz_snappy_ref.h (fuzz.yaml) |
| C codecs through `zukomp_static_api()` | every committed codec fixture decodes, one-shot and streamed, to its regenerated plaintext, through the archive alone with zukomp uninstalled; limits straddled; the malformed DEFLATE corpus gets its RFC 1951 verdict, so a consumer bound to another miniz than the archive's patched one fails (#187) | consumer.yaml (tools/check-linking.sh, tools/zukomplink test-static-table.R) |
| `zukomp_static_api()` against `zukomp_api()` | differential: the two tables give identical bytes and verdicts for every codec, level, fixture and malformed input (524 comparisons) | tools/check-static-differential.R (consumer.yaml, via check-linking.sh) |
| `zukomp_static_api()`, no R           | round trips, limit straddle, sniff and four threads on an uninitialised table, under ASan and UBSan | native-checks.yaml, `ctest` job (`make -C ctest static`, `static-asan`) |
| C ABI table, to a consumer            | a separate package drives the table; core limits bind on its own third-party codec                       | consumer.yaml (tools/zukomptest)                             |
| C ABI table, on worker threads        | each thread's zstd, lz4-frame and lz4-block decodes and encodes, own states reused through reset, equal the single-threaded ones; ThreadSanitizer finds no race, and does find one when the states are shared (#133) | consumer.yaml (tools/zukomptest, test-threads.R); native-checks.yaml, `ctest` job (`make -C ctest tsan`, `tsan-negative`) |
| ZIP reader in `libzukomp.a`, decode   | round trip: members of a zukomp-built `probe.zip` extract to the bytes compressed                        | consumer.yaml (tools/check-linking.sh, tools/zukomplink)     |
| ZIP reader in `libzukomp.a`, decode   | Python `zipfile`'s archives list and extract to what `zipfile` reads; one-field hostile edits are read or refused as APPNOTE.TXT declares, refusals classed | tools/check-zip-reader.py over fuzz/corpus/zip/ (fuzz.yaml replay) |
| ZIP reader in `libzukomp.a`, decode   | under fuzzing: a success delivers the declared size with the declared CRC-32, the iterator, `extract_to_mem` and `extract_to_callback` agree, a refusal carries an `mz_zip_error` | fuzz/archive/fuzz_zip_reader.c (fuzz.yaml)                   |
| ZIP writer in `libzukomp.a`, encode   | the bytes the other side received: Python `zipfile` (testzip, names in order, each member's bytes, the CRC-32 against `zlib.crc32`, `date_time` as the given time's UTC fields or zero) and `unzip -t` read what each writer path wrote (heap and write callback, members whole and through a read callback, stored) | consumer.yaml, platforms.yaml (tools/check-linking.sh, tools/check-zip-writer.py) |
| ZIP writer in `libzukomp.a`, encode   | round trip through miniz's reader on every writer path, CRC-32 against an R implementation; the date and time fields read from both headers by offset against R's UTC calendar, at both ends of the DOS range; the same bytes twice across a clock tick, in four time zones, and equal to a committed `written.zip` on every leg | tools/zukomplink/tests/testthat/test-writer.R (consumer.yaml, platforms.yaml) |
<!-- markdownlint-enable MD013 -->

## Objects

One row per object that outlives the call that made it. "Sequences" is
the test of its out-of-order use. The guard columns name the test, or
say why the guard cannot apply.

<!-- markdownlint-disable MD013 -->
| Object                      | Sequences                                                                                                                         | Fork                                                                                                                                                                                                       | Unwind                                                                                                                                                                                                                                                                  | Owner                                                                                                                                                                                       |
| --------------------------- | --------------------------------------------------------------------------------------------------------------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `zu_encoder` (C ABI handle) | tests/testthat/test-lifecycle.R (design 9's lifecycle, every codec, through `zu_test_sequence()`); fuzz/fuzz_lifecycle.c (a model, all nine codecs since #189) | n/a: heap memory only, no descriptor, socket, thread or PID-bound state (zstd built without ZSTD_MULTITHREAD), so a forked child holds its own copy-on-write copy and may use or free it without touching the parent's | the core never longjmps; zukomp's own R path creates the owning external pointer before the handle (#78) and frees it from the finalizer on an interrupt: tests/testthat/test-memory.R, the two stream-handle tests, which count handles with `zu_test_stream_live()` | the caller, through `zu_encoder_free()` (NULL-safe, safe in every state); opts are copied, the vtable is static, `zu_buffer` is used only inside one call |
| `zu_decoder` (C ABI handle) | tests/testthat/test-lifecycle.R (as above); fuzz/fuzz_lifecycle.c (a model, the one-shot API and an allocation balance, all nine codecs) | n/a: as for `zu_encoder`; heap memory only                                                                                                                                                                 | as for `zu_encoder`: tests/testthat/test-memory.R, the two stream-handle tests                                                                                                                                                                                          | the caller, through `zu_decoder_free()` (NULL-safe, safe in every state); lz4 and zstd contexts run without stableSrc/stableDst, so no caller pointer is kept                                 |
<!-- markdownlint-enable MD013 -->

## Limits

One row per limit the package enforces. "Straddled by" is the test of
`limit - 1`, `limit` and `limit + 1` on every path that reaches it.

<!-- markdownlint-disable MD013 -->
| Limit                                     | Unit                                     | Straddled by                                                                                   |
| ----------------------------------------- | ---------------------------------------- | ---------------------------------------------------------------------------------------------- |
| `max_output`, framed codecs and identity  | decoded bytes                            | tests/testthat/test-limit-edges.R (every codec, whole and every chunking), test-frames.R, test-limits.R |
| `max_output`, DEFLATE family and lz4-block | decoded bytes                           | tests/testthat/test-limit-edges.R (every codec, whole and every chunking; nothing delivered past the limit) |
| `expected_size` (`ZU_DEC_EXPECTED_SIZE`)  | decoded bytes                            | tests/testthat/test-limit-edges.R (every codec, the one-shot ABI and every chunking)           |
| `max_ratio`                               | decoded bytes per consumed byte          | tests/testthat/test-limit-edges.R (the exact ratio whole-buffer; below it at every chunking; a mixed payload at several windows, design 22 decision 22) |
| one-shot sink capacity                    | decoded bytes                            | tests/testthat/test-limits.R, test-frames.R (`length - 1` and `length`)                        |
| zstd `windowLogMax`, derived from `max_output` | window bytes, 2^23 to 2^27          | tests/testthat/test-limit-edges.R (hand-built frames at 2^23, 2^24 and 2^27 and the next window up) |
| level range per codec                     | codec-native level                       | tests/testthat/test-limit-edges.R (`level_min - 1` to `level_max + 1` from `komp_codecs()`, R and C paths) |
| DEFLATE family miniz slice                | input bytes per miniz call, 2^31 - 1     | tests/testthat/test-limit-edges.R (lowered through `zu_test_deflate_slice()`, every pull request; the real value at 2^31 - 3 to 2^31 + 2 under `ZUKOMP_HUGE_TESTS`, weekly in `huge-tests.yaml`, #101) |
| `zu_compress_bound()` per codec           | input bytes, 0 to 2^53                   | tests/testthat/test-one-shot-compress.R (a bound at least the size and monotone, or a refusal) |
| `max_output`/`max_ratio` narrowing from R | whole numbers up to 2^53 / `INT_MAX`     | tests/testthat/test-arg-narrowing.R (2^53 and 2^53 + 2; `INT_MAX` and one more; R's own refusal under snapshot, since C refuses the same values, #143) |
| output sink growth (`zu_grow`)            | bytes, `SIZE_MAX`                        | tests/testthat/test-limits.R (`zu_test_grow_edge()`: `SIZE_MAX - 1`, `SIZE_MAX` and one past, #143; `zu_test_grow()` far from the edge) |
| lz4-block compressor input (`LZ4_MAX_INPUT_SIZE`) | uncompressed bytes, about 2 GiB   | tests/testthat/test-lz4.R, lowered through `zu_test_lz4b_ceilings()`: the real value needs a 2 GiB input |
| lz4-block decoder input (liblz4's `int`)  | compressed bytes, 2^31 - 1               | tests/testthat/test-lz4.R, lowered likewise; a block past the compressor's ceiling decodes (#77) |
| lz4-block `expected_size` ceiling         | decoded bytes, `INT_MAX`                 | tests/testthat/test-lz4.R (`INT_MAX + 1` refused before allocating, and a tighter `max_output` wins; `INT_MAX` itself is a 2 GiB allocation and is not run, #143) |
| DEFLATE match distance against the window (patch 0002) | bytes back, 32768 or bytes emitted so far | tests/testthat/test-malformed.R (distances one past the bytes emitted refused; valid streams swept across the 32 KiB window edge at one-byte chunks) |
| drive-loop calls that move nothing        | consecutive calls, 2                     | tools/zukomptest/tests/testthat/test-stuck-codec.R (consumer.yaml: a third-party codec that stalls is stopped, one that progresses is not) |
| ZIP writer's DOS date range (patch 0007)  | seconds since the epoch, UTC: 1980-01-01 00:00:00 to 2107-12-31 23:59:58 | tools/zukomplink/tests/testthat/test-writer.R (each end, one second either side, the epoch, a day before it and 400 days past the end; clamped. consumer.yaml, platforms.yaml) |
| snappy-raw declared length against its input (`ZU_INT_SNAPPY_RATIO`) | decoded bytes per input byte, 22 | ctest/test_limits.c `zkt_snappy_raw_ratio()`, reading the allocation through `zu_int_snappy_largest_request()`: 4000 bytes declaring 22 times that are admitted and the 88000-byte stage asked for; one byte more is refused with no request over 64 KiB; six bytes declaring 2^32 - 1 under no limit ask for nothing over 64 KiB, whole and gathered (#190) |
| snappy-raw input held (`ZU_INT_SNAPPY_COST`) | input bytes: the length's bytes plus 6 per declared byte | ctest/test_limits.c `zkt_snappy_raw_input_cap()`, tests/testthat/test-snappy.R "holds no more input than a block of its length can need": blocks built from the format at the bound and one under decode at every chunking, held in at most the bound; one byte over is refused on the call that brings it, alone and after the rest, and at the end at every chunking (#186) |
| snappy-raw length (`ZU_INT_SNAPPY_LEN_MAX`), decoding | decoded bytes, 2^32 - 1 | tests/testthat/test-snappy.R "snappy-raw's length is 32 bits": 2^32 - 2 and 2^32 - 1 are lengths, refused by `max_output`; 2^32 is no length (`zukomp_invalid_data`) |
| snappy-raw length (`ZU_INT_SNAPPY_LEN_MAX`), encoding | uncompressed bytes, 2^32 - 1 | tests/testthat/test-snappy.R "snappy-raw's length is 32 bits": `zu_compress_bound()` at 2^32 - 1 and 2^32, on 64-bit builds; the gather's own refusal at 2^32 input bytes is not run, since reaching it holds 4 GiB twice |
| snappy-frame chunk data (`ZU_INT_SNAPPY_CHUNK`) | uncompressed bytes per chunk, 65536 | tests/testthat/test-snappy.R "holds chunks to 64 KiB of data" (65535 and 65536 decode; 65537 refused; compressed and uncompressed chunks) and "writes 64 KiB chunks" |
| snappy-frame compressed body (`ZU_INT_SNAPPY_ENC_MAX`) | body bytes, 76490 | tests/testthat/test-snappy.R "holds chunks to 64 KiB of data" (76489 and 76490 read and refused as invalid data; 76491 refused unread as unsupported) |
<!-- markdownlint-enable MD013 -->

The DEFLATE `max_output` and `expected_size` rows were not only untested:
running the straddle while writing this file found #64, a valid stream
rejected when it ends exactly at the limit. test-limit-edges.R now
sweeps every input chunking for it.
