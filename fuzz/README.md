# Fuzzing

Thirteen libFuzzer targets: twelve over the parsers and encoders, and one over the stream
handles' lifecycle. They link the pure-C core with no R
in the process, which is only possible while `src/zu_internal.h` stays free
of R — an `Rinternals.h` error when building here means something leaked
into the core.

```sh
fuzz/build.sh          # needs clang with libFuzzer
fuzz/run.sh 60         # 60 seconds per target
```

| target | what it exercises |
|---|---|
| `fuzz_decode_gzip` / `_zlib` / `_raw` | whole-stream decode per codec |
| `fuzz_decode_zstd` / `_lz4_frame` / `_lz4_block` | the same, for the codecs added in #55: zukomp's driving of libzstd and liblz4 (stall classification, frame continuation, lz4-block's size search), not the libraries themselves, which are fuzzed upstream |
| `fuzz_decode_snappy_raw` / `_snappy_frame` | the same, for the Snappy codecs added in #173, against decoders written from Google's format descriptions alone (`fuzz_snappy_ref.h`): verdict and every byte must agree |
| `fuzz_roundtrip` | every codec's encoder at fuzzer-chosen levels, chunkings and flushes, decoded back by zukomp and by the codec's reference |
| `fuzz_gzip_header` | the gzip header parser alone, byte at a time |
| `fuzz_sniff` | detection over arbitrary bytes |
| `fuzz_stream_boundaries` | decode with fuzzer-chosen chunk splits, all nine codecs (both Snappy codecs since #189), against the whole-buffer decode and at `max_output` and `expected_size` of the decoded size |
| `fuzz_lifecycle` | fuzzed sequences of process, finish, reset, free and injected failures on encoder and decoder handles, all nine codecs (both Snappy codecs since #189), checked against a model of design 9's handle lifecycle, against the one-shot API, and against an allocation balance. Its seeds are in `corpus/lifecycle/` (see the README there) |
| `fuzz_zip_reader` | the ZIP reader `libzukomp.a` ships (#37), built as the archive builds it: open from memory, stat, locate, extract through the iterator, into memory and through a write callback, with oracles (below) |

Two decisions worth knowing:

**Decoders run under a 16 MiB output cap.** Fuzzing a decompressor without
one just rediscovers decompression bombs and reports them as OOM. The cap
keeps findings about memory safety, which is what the fuzzer is good at.

**`fuzz_gzip_header` drives the parser directly** rather than through a full
decode, so every input is spent on the highest-risk code in the package
instead of on DEFLATE.

**`fuzz_zip_reader` has oracles, not only sanitizers.** It aborts when a
refusal carries no `mz_zip_error`, when a success delivers other than the
entry's declared size or CRC-32 (computed with its own table, not miniz's),
or when the iterator, `mz_zip_reader_extract_to_mem()` and
`mz_zip_reader_extract_to_callback()` disagree. Its
source is in `archive/`, outside `build.sh`'s `fuzz_*.c` loop, because it
compiles `miniz.c` alone with the archive's defines rather than with the
core. With `ZU_FUZZ_ZIP_DUMP` set it prints what it read, which
`tools/check-zip-reader.py` compares with Python's `zipfile`.

## The archive layer's harnesses

`zuar/` holds the three harnesses that came with the archive layer
(#208): `zip.c`, `cfb.c` and `tar.c`, over the readers in `src/zuar/`.
They are not built here. `fuzz.yaml`'s `fuzz-zip`, `fuzz-cfb` and
`fuzz-tar` jobs build each through r-actions' `fuzz.yml`, seeded from
`tests/testthat/fixtures-archive/`, with a reach floor of its own. Each
states its oracle in its header comment, and each also opens about half
its inputs by path and requires what the memory route gave
(`zuar/path_route.h`). With `-DZUAR_FUZZ_MAIN` each builds a replay
driver that needs no libFuzzer.

## Corpus

`corpus/seed/` is generated from the committed interop fixtures by
`tools/make-fuzz-corpus.sh`. `corpus/regressions/` holds minimised crashers
and is never pruned. `corpus/zip/` is committed: ZIP seeds from
`tools/make-zip-corpus.py` (`--check` regenerates and diffs), with a
`MANIFEST.tsv` that declares from APPNOTE.TXT whether each must be read or
refused.

## When a target crashes

1. Minimise: `fuzz/build/fuzz_x -minimize_crash=1 crash-<hash>`
2. Commit the minimised input to `corpus/regressions/`.
3. **Add a testthat regression test.** A fuzz finding without one is a
   finding that can come back silently.
