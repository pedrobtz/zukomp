# Assurance

How this package meets the shared `assurance.md` rules. CI checks this
file (r-actions `assurance.yml`), so keep the headings and table
columns as they are.

- **Statuses:** a cell is a fact, `gap #<issue>` or `n/a: <reason>`.
- **Kinds:** delete the ones that do not apply.
- **Tables:** delete a table only when no kind requires it. Delete the
  example rows.

## Kinds

`compiled` `untrusted-input` `spec` `lifecycle` `emits`

## Required checks

`Where` names the workflow file under `.github/workflows/` that runs the
check. Add `(own)` when that workflow is the package's own rather than a
call to r-actions.

| Check         | Status  | Where              |
| ------------- | ------- | ------------------ |
| sanitizers    | done    | native-checks.yaml |
| valgrind      | done    | native-checks.yaml |
| rchk          | done    | native-checks.yaml |
| gctorture     | done    | gctorture.yaml     |
| analyzers     | done    | native-checks.yaml |
| alloc-failure | done    | alloc-failure.yaml |
| mutation      | gap #18 |                    |
| fuzz          | done    | fuzz.yaml          |
| fuzz-reach    | done    | fuzz.yaml          |

## Boundaries

One row per boundary the package crosses. An oracle knows the answer:

- a conformance suite or test vectors;
- a reference implementation;
- a round trip;
- equivalent inputs compared;
- the bytes the other side received.

"No crash" is not an oracle.

<!-- markdownlint-disable MD013 -->
| Boundary                         | Oracle                                                                  | Carried by |
| -------------------------------- | ----------------------------------------------------------------------- | ---------- |
| Format detection (magic numbers) | the magic numbers as APPNOTE.TXT 4.3.7/4.3.16, POSIX ustar, GNU tar and [MS-CFB] 2.2 state them; files from reference writers (`zip::zip()`, `utils::tar()`, system GNU tar or bsdtar); path and raw routes compared; under gzip, zstd and lz4 (RFC 1952, RFC 8878, the LZ4 frame format's magic numbers), the system tools' output is `"tar"` and a gzip of a ZIP, a Compound File, random bytes or a pre-POSIX tar is `NA`; ctest `zuar_outer_detect()` at each magic's length and one short | test-format.R, test-codecs.R, ctest/test_core.c |
| ZIP read | Go `archive/zip` testdata (go1.25.0) against its `reader_test.go` answers; differential with `zip::zip_list()` and `zip::unzip()` over every corpus file (design §7 lists the differences); path and raw routes compared; CRC-32 of a flipped byte; hostile fixtures each raising its subclass; fuzz oracle (declared size and an independent CRC-32 of the delivered bytes, two chunkings agree) | test-zip-read.R, test-hostile.R, tools/fuzz/zip.c |
| ZIP method 93 (Zstandard) | the stored twin: `codecs/zstd.zip`'s members (frames written by the system's `zstd`, decoded again by `zstd -d` in the test, required in coverage.yaml) read, streamed and extracted to `codecs/zstd-stored.zip`'s bytes, over the path and raw routes; a declared size one under and one over what the frame decodes to refused with nothing past it handed over; a cut frame and bytes after it `_malformed`; a wrong CRC-32 `_crc` after the whole member; ctest with frames from zukomp's encoder (sizes ±1, CRC, cut); the fuzz oracle as for ZIP read | test-codecs.R, ctest/test_core.c, tools/fuzz/zip.c |
| Outer compression (tar in gzip, zstd, lz4) | the system tools: every Stage 5 reference tar compressed by `gzip -n`, `zstd` and `lz4` (`fixtures/codecs/`), and again by the tools on the machine (required in coverage.yaml), lists exactly as the plain tar and reads the same bytes, by `archive_list()`, `archive_read()` (raw and text), `archive_stream()` (chunks of 100) and `archive_extract()` (members in reverse order; links with `links = TRUE`), path and raw routes; R's `gzfile()` as a fourth writer; equivalent inputs: gnu.tar cut in two, each half compressed alone and the outputs joined, reads as gnu.tar; what a caller receives before a failure: each stream cut in its header, its middle and each of its last 16 bytes is `_malformed` from every reader with nothing delivered and nothing extracted, a flipped checksum byte `_crc` with nothing delivered, bytes after the stream (`junk`, one zero, 600 zeros) `_malformed`; bzip2, xz and compress still `_format`; ctest: zukomp-encoded tars from memory and a path, members read in reverse order, two streams concatenated, every cut length refused, `zuar_dstream_*` skip, rewind, short read past the end and a sticky bound; fuzz oracle (opens only if zukomp's decoder in one piece decodes the input whole, members compared with those bytes, the detection head their first block) | test-codecs.R, test-tar.R, ctest/test_core.c, tools/fuzz/tar.c |
| ZIP write | the bytes other readers get: `utils::unzip()`, `zip::unzip()`, zuarchive's own reader, Info-ZIP `unzip -t` / `-p` and `bsdtar -tf` / `-xf` (required in coverage.yaml, `ZUARCHIVE_SYSTEM_TOOLS=required`), member bytes compared; the central directory and local headers read field by field per APPNOTE.TXT by the test itself (order, methods, flags, MS-DOS times, no host fields, ZIP64 records); golden SHA-256 of two archives, and the same bytes under `LC_ALL=C` and hostile `options()`; ZIP64 sizes at `0xFFFFFFFF - 1`, `0xFFFFFFFF`, `+ 1` and counts 65534 to 65536 read back by `zip::unzip()`; ctest round trip through the C reader | test-zip-write.R, ctest/test_core.c |
| Extraction paths | a listing of `exdir`'s parent before and after each member of the traversal corpus (`..`, absolute, drive letter, drive-relative, backslash, NUL, duplicates, file-as-directory, symlink, Windows device and trailing-dot names): nothing written outside, each refused with `_path`; path, raw and handle routes compared; the cleaner's rules table on both Windows and POSIX settings; extraction compared with `zip::unzip()`'s and with the bytes `archive_read()` returns; nothing overwritten, a planted symlink not followed | test-extract.R, ctest/test_core.c |
| Compound File read | reference implementation: Python `olefile` 0.47 (`DEFECT_INCORRECT`) lists and reads every file of `fixtures/cfb/` (two trees written in versions 3 and 4, `zuxlsx`'s five OLE2 files, two of them by msoffcrypto-tool) and a 7 MB file whose FAT runs into the DIFAT, path, type, size, time and bytes compared, over the path and raw routes (required in coverage.yaml, `ZUARCHIVE_SYSTEM_TOOLS=required`); the version 3 and 4 trees compared with each other; a pinned listing order; the 21 hostile `cfb-*.cfb` each raising its subclass with an intact stream still read, and offered to olefile too (design §7 lists the six it reads around); a stream straddling the mini stream's declared size (519/520/521), streams of 4095/4096/4097 bytes about the mini cutoff and a 64-byte name (66 refused), read against olefile; truncation and random damage giving a classed condition or the right bytes; a broken chain delivering nothing, a stream cut inside its second 64 KiB run included; fuzz oracle (declared size delivered on success and nothing on `_malformed`, three chunkings agree, case-folded duplicate rule, `max_entries` and `max_total` straddled on reopen); ctest over a hand-laid file | test-cfb.R, test-hostile.R, tools/fuzz/cfb.c, ctest/test_core.c |
| tar read | Go `archive/tar` testdata (go1.25.0, 42 files) against its `reader_test.go` headers (name, type, size, mtime, link target, CRC-32 of the bytes) and Go's `TestReadTruncation` table (design §7 lists the differences); reference writers: archives by `utils::tar()`, GNU tar 1.35 (gnu, pax) and bsdtar 3.5.3 listed and read against `utils::untar()`'s list and extraction and against `gtar -tf` and `bsdtar -tf` (required in coverage.yaml); path and raw routes, whole and chunked (1, 7, 512, 513, 65536) compared; pax and GNU records at 1 MiB - 1, 1 MiB, 1 MiB + 1; input under the magic numbers of bzip2, xz and compress refused, and of gzip, zstd and lz4 decoded (the Outer compression row); the 16 hostile `tar-*` each raising its subclass when listed, read and extracted; a truncated member delivering nothing, a file cut mid-stream delivering its last whole chunks; the test builder checked against `utils::untar()`, GNU tar and bsdtar; fuzz oracle (bytes equal to the input at the data offset, three chunkings agree, duplicate rule, writer round trip, `max_entries` and `max_total` straddled on reopen); ctest: Go's `parseNumeric` and `parsePAXTime` vectors, checksums, magics | test-tar.R, test-tarbuild.R, test-hostile.R, tools/fuzz/tar.c, ctest/test_core.c |
| tar write | the bytes other readers get: `utils::untar()` (list and extract), GNU tar and bsdtar (`-tf`, `-xf`; required in coverage.yaml), names of 99/100/101/255 bytes and non-ASCII, members of 0, 511, 512 and 513 bytes, bytes compared; each header read field by field per POSIX ustar and pax by the test itself (`tar_layout()`: magic, version, mode, owner, checksum, size, mtime, pax `path` record only past 100 bytes or for non-ASCII, the name cut at a character boundary, two zero blocks at the end); golden SHA-256 of two archives, the same bytes under `LC_ALL=C`, hostile `options()` and another time zone; mtime 0 and 8^11 - 1 written, one past refused; names of 65534/65535 read back by bsdtar, 65536 refused; a refused write leaves the target untouched; extraction round trip; ctest: pax `size` record at 8^11, the 100/101 threshold, write-then-read through the C reader | test-tar-write.R, ctest/test_core.c |
| Extraction links | with `links = FALSE`, ZIP and tar symbolic and hard links refused before anything is written; with `links = TRUE`, symbolic links inside `exdir` written (`Sys.readlink()` and the bytes reached through them compared, ZIP and tar alike), targets out of `exdir`, absolute, drive, backslash, `..` after a name, `exdir` itself, a file written through a link member, hard links out, absent, later or to a directory refused with nothing written in `exdir`'s parent; hard links extracted as copies (changing one leaves the other); the Windows privilege refusal's class and message, and the branch the machine takes; `zuar_link_resolve()`'s rules table in C and through R | test-extract.R, test-hostile.R, ctest/test_core.c |
<!-- markdownlint-enable MD013 -->

## Objects

One row per object that outlives the call that made it. "Sequences" is
the test of its out-of-order use (abort then read, use after end, use
after free). The guard columns name the test, or say why the guard
cannot apply.

<!-- markdownlint-disable MD013 -->
| Object         | Sequences | Fork    | Unwind  | Owner   |
| -------------- | --------- | ------- | ------- | ------- |
| archive handle | test-handle.R: raw vector dropped then `gc()`; caller's vector changed after open; `serialize()` and `saveRDS()` round trips raise `zuarchive_error`; foreign pointer with the class; release then use; release twice then `gc()`; path file replaced (same and other format), emptied, deleted and restored; forced format; working directory changed; `archive_stream()` callback erroring on chunk 2 then a fresh read and stream of the whole member, callback releasing the handle mid-stream, path deleted mid-stream, reentrant read and `gc()` in the callback, a restored handle refused before the callback runs, 50 failed streams then a read | test-handle.R "a forked child uses the handle" (detects and reads a member): no descriptor, lock or PID is held between calls, so a child has a private copy of plain memory | no R allocation while C holds `malloc` memory or a `FILE*`: the pointer and its finalizer exist before the handle (`zuarchive_open()`), `zuar_read_head()` opens and closes within the call, and conditions are raised in R after C returns; the ZIP, Compound File and tar readers hold their `zuar_zip`, `zuar_cfb` or `zuar_tar` (memory, `FILE*`, buffers), and `archive_extract()` and the tar writer their output `FILE*`, under `R_UnwindProtect()`, closed on any exit (a tar's outer-compression decoder and a method 93 member's are owned by the `zuar_tar` and `zuar_zip` and freed with them) (test-handle.R stream sequences; alloc-failure.yaml); valgrind leak check in native-checks.yaml | the external pointer owns the `zuar_handle` and frees it in an idempotent finalizer (`onexit = TRUE`); R owns the raw vector, kept alive by the pointer's protected slot; the handle owns its copy of the path |
<!-- markdownlint-enable MD013 -->

## Limits

One row per limit the package enforces. "Straddled by" is the test of
`limit - 1`, `limit` and `limit + 1` on every path that reaches it.

| Limit                    | Unit                 | Straddled by |
| ------------------------ | -------------------- | ------------ |
| Format detection window  | bytes read from the start of a file (512) and needed for each magic number (ustar 263, GNU 265) | test-format.R: "a path and its bytes give the same answer" (511, 512, 513), "a tar magic number cut short" (262/263/264, 264/265/266) |
| `max_entries` (ZIP)      | members, counted at open | test-limits.R "max_entries": limits 2, 3, 4 against 3 members, stored and DEFLATE, by `archive_list()`, `archive_read()` and `archive_stream()` over the path and raw routes; ctest |
| `max_name` (ZIP)         | stored name bytes, at open | test-limits.R "max_name": limits 9, 10, 11 against a 10-byte name, stored and DEFLATE; a UTF-8 name (5 bytes) at 4/5 and a code page 437 one (stored 4, shown 5) at 3/4; every reader and route (`archive_extract()` included, which writes nothing when refused) |
| `max_total` (ZIP)        | declared uncompressed bytes of all members, at open | test-limits.R "max_total": limits 99, 100, 101 against 100 declared bytes, stored and DEFLATE, every reader and route |
| `max_member` (ZIP)       | declared uncompressed bytes of one member, before inflating | test-limits.R "max_member": limits 99, 100, 101 against a 100-byte member, stored and DEFLATE, every reader and route; ctest |
| `max_ratio` (ZIP)        | declared uncompressed over compressed bytes of one member, before inflating | test-limits.R "max_ratio": limits (u - 1)/c, u/c, (u + 1)/c on DEFLATE, every reader and route; stored at 1, the lowest limit; test-hostile.R bomb-ratio.zip refused, then read under 1100 |
| ZIP name length (write) | name bytes, the ZIP field's 65535 | test-zip-write.R "names up to 65535 bytes": 65534 and 65535 written and read back, 65536 refused with `_path` |
| ZIP64 member size (write) | bytes, `0xFFFFFFFF` | test-zip-write.R: members of `0xFFFFFFFF - 1`, `0xFFFFFFFF` and `+ 1` bytes, each with a member after it, ZIP64 records and offsets checked and read back (4 GiB tests); ctest `zuar_zipw_needs_zip64` and `zuar_zipw_entry_ok` at each threshold |
| ZIP64 entry count (write) | members, `0xFFFF` | test-zip-write.R: 65534, 65535 and 65536 members, ZIP64 records present from 65535, read back by `zip::unzip()`; ctest |
| `max_entries` (CFB)      | storages and streams listed, at open | test-limits.R "max_entries straddles the entries listed on the CFB path": limits 2, 3, 4 against 3 entries, with a mini and a regular stream, by `archive_list()`, `archive_read()` and `archive_stream()` over the path and raw routes; ctest; tools/fuzz/cfb.c at the found count and one below |
| `max_name` (CFB)         | bytes of the UTF-8 path, root name included, at open | test-limits.R "max_name straddles a path's bytes on the CFB path": 22/23/24 against a 23-byte path, and 15/16/17 against a 16-byte path of non-ASCII names (14 UTF-16 units), every reader and route; ctest |
| `max_total` (CFB)        | declared bytes of all streams, at open | test-limits.R "max_total straddles the declared bytes of all streams on the CFB path": 99/100/101 (mini streams) and 5099/5100/5101 (regular), every reader and route; ctest; tools/fuzz/cfb.c at the found total and one below |
| `max_member` (CFB)       | declared bytes of the stream read, before its first byte | test-limits.R "max_member straddles a stream's declared bytes on the CFB path": 99/100/101 (mini) and 4999/5000/5001 (regular), `archive_read()` and `archive_stream()` over both routes, listing unaffected, another stream still read; ctest |
| `max_ratio` (CFB)        | n/a: nothing is compressed, every stream's ratio is 1 | test-limits.R "max_ratio does not bind on the CFB path": the lowest limit, 1, reads a 5000-byte stream of zeros |
| `max_entries` (tar)      | members listed (pax, GNU and global records not counted), as the walk reaches each at open | test-limits.R "max_entries straddles the members listed on the tar path": limits 2, 3, 4 against 3 members (one named by pax, one by GNU), by `archive_list()`, `archive_read()`, `archive_stream()` and `archive_extract()` over the path and raw routes; tools/fuzz/tar.c at the found count and one below |
| `max_name` (tar)         | bytes of the UTF-8 name after pax and GNU records, at open | test-limits.R "max_name straddles a name's UTF-8 bytes on the tar path": len - 1, len, len + 1 for a ustar name, a prefix + name, a non-ASCII pax path and a 150-byte GNU long name, every reader and route |
| `max_total` (tar)        | listed bytes of all members (0 for directories and links), at open | test-limits.R "max_total straddles the listed bytes of all members on the tar path": 99/100/101 and 5099/5100/5101 with a directory and a link counting nothing, every reader and route; ctest; tools/fuzz/tar.c at the found total and one below |
| `max_total` (tar in gzip, zstd, lz4) | every byte the outer compression decodes to (the whole tar: headers, padding, end blocks), counted as it decodes, at open; the members' sum is checked as well and is never larger | test-limits.R "max_total straddles the bytes an outer compression decodes to": d - 1, d, d + 1 for utils.tar (d = 9728, its members' sum far below) in gzip, zstd and lz4, every reader and route; "an outer compression's bomb is refused by max_total and by max_ratio" (8 MiB of zeros under 1 MiB); ctest d - 1 and d for each codec; tools/fuzz/tar.c at the decoded count and one below |
| `max_member` (tar)       | bytes of the member read, before its first byte | test-limits.R "max_member straddles a member's bytes on the tar path": 99/100/101 and 4999/5000/5001, read, stream and extract over both routes, listing unaffected, another member still read; ctest |
| `max_ratio` (tar)        | n/a: nothing is compressed | test-limits.R "max_ratio does not bind on the tar path": the lowest limit, 1, reads 5000 zeros |
| `max_ratio` (tar in gzip, zstd, lz4) | bytes the outer compression decodes to over the compressed input's bytes, counted as it decodes, at open | test-limits.R "max_ratio straddles the decoded over the compressed bytes of an outer compression": (d - 1)/c, d/c, (d + 1)/c for utils.tar in gzip, zstd and lz4, every reader and route; the bomb under 100; ctest (d - 1)/c and d/c for each codec; tools/fuzz/tar.c at the decoded ratio and one decoded byte below |
| `max_ratio` (ZIP method 93) | declared uncompressed over compressed bytes of one member, before decoding, as for DEFLATE | test-limits.R "max_ratio straddles a method 93 member's declared bytes": (u - 1)/c, u/c, (u + 1)/c |
| Method 93 declared size  | bytes a zstd member decodes to, against its declared size | test-codecs.R "a method 93 member that decodes past, or short of, its declared size is refused": size - 1 and size + 1 `_malformed`, size read (the stored-twin test); ctest the same three |
| Detection window under outer compression | decoded bytes looked at (512) and needed for ustar's magic (263) | test-codecs.R "archive_format() names only a tar inside an outer compression": whole gzip streams of 262, 263 and 264 decoded bytes (`NA`, `"tar"`, `"tar"`) by path and raw; a stream corrupt within its first block `NA`; tools/fuzz/tar.c the head equal to the first min(512, d) decoded bytes |
| tar special record size  | bytes of a pax header or GNU long name (1 MiB) | test-tar.R "a pax or GNU record up to 1 MiB is read": 2^20 - 1, 2^20, 2^20 + 1 for both kinds |
| tar name length (write)  | name bytes, 65535 | test-tar-write.R "a tar name of 65535 bytes": 65534 and 65535 written and read back (zuarchive, bsdtar), 65536 refused with `_path`; ctest |
| tar pax thresholds (write) | name bytes (100), size bytes (8^11), mtime seconds (8^11 - 1) | test-tar-write.R: names of 99/100/101 bytes, mtime 0 and 8589934591 written, -1 and 8589934592 refused; ctest `zuar_tarw_header()` at 8^11 - 1 and 8^11 bytes and at the time bounds |
