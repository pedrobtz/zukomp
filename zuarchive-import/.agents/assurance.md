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
| Format detection (magic numbers) | the magic numbers as APPNOTE.TXT 4.3.7/4.3.16, POSIX ustar, GNU tar and [MS-CFB] 2.2 state them; files from reference writers (`zip::zip()`, `utils::tar()`, system GNU tar or bsdtar); path and raw routes compared | test-format.R |
| ZIP read | Go `archive/zip` testdata (go1.25.0) against its `reader_test.go` answers; differential with `zip::zip_list()` and `zip::unzip()` over every corpus file (design §7 lists the differences); path and raw routes compared; CRC-32 of a flipped byte; hostile fixtures each raising its subclass; fuzz oracle (declared size and an independent CRC-32 of the delivered bytes, two chunkings agree) | test-zip-read.R, test-hostile.R, tools/fuzz/zip.c |
| ZIP write | the bytes other readers get: `utils::unzip()`, `zip::unzip()`, zuarchive's own reader, Info-ZIP `unzip -t` / `-p` and `bsdtar -tf` / `-xf` (required in coverage.yaml, `ZUARCHIVE_SYSTEM_TOOLS=required`), member bytes compared; the central directory and local headers read field by field per APPNOTE.TXT by the test itself (order, methods, flags, MS-DOS times, no host fields, ZIP64 records); golden SHA-256 of two archives, and the same bytes under `LC_ALL=C` and hostile `options()`; ZIP64 sizes at `0xFFFFFFFF - 1`, `0xFFFFFFFF`, `+ 1` and counts 65534 to 65536 read back by `zip::unzip()`; ctest round trip through the C reader | test-zip-write.R, ctest/test_core.c |
| Extraction paths | a listing of `exdir`'s parent before and after each member of the traversal corpus (`..`, absolute, drive letter, drive-relative, backslash, NUL, duplicates, file-as-directory, symlink, Windows device and trailing-dot names): nothing written outside, each refused with `_path`; path, raw and handle routes compared; the cleaner's rules table on both Windows and POSIX settings; extraction compared with `zip::unzip()`'s and with the bytes `archive_read()` returns; nothing overwritten, a planted symlink not followed | test-extract.R, ctest/test_core.c |
| tar and Compound File | reference readers and writers (`utils`, system tar, olefile), round trips | gap #21    |
<!-- markdownlint-enable MD013 -->

## Objects

One row per object that outlives the call that made it. "Sequences" is
the test of its out-of-order use (abort then read, use after end, use
after free). The guard columns name the test, or say why the guard
cannot apply.

<!-- markdownlint-disable MD013 -->
| Object         | Sequences | Fork    | Unwind  | Owner   |
| -------------- | --------- | ------- | ------- | ------- |
| archive handle | test-handle.R: raw vector dropped then `gc()`; caller's vector changed after open; `serialize()` and `saveRDS()` round trips raise `zuarchive_error`; foreign pointer with the class; release then use; release twice then `gc()`; path file replaced (same and other format), emptied, deleted and restored; forced format; working directory changed; `archive_stream()` callback erroring on chunk 2 then a fresh read and stream of the whole member, callback releasing the handle mid-stream, path deleted mid-stream, reentrant read and `gc()` in the callback, a restored handle refused before the callback runs, 50 failed streams then a read | test-handle.R "a forked child uses the handle" (detects and reads a member): no descriptor, lock or PID is held between calls, so a child has a private copy of plain memory | no R allocation while C holds `malloc` memory or a `FILE*`: the pointer and its finalizer exist before the handle (`zuarchive_open()`), `zuar_read_head()` opens and closes within the call, and conditions are raised in R after C returns; the ZIP readers hold their `zuar_zip` (memory, `FILE*`, inflate buffers) under `R_UnwindProtect()`, closed on any exit (test-handle.R stream sequences; alloc-failure.yaml); valgrind leak check in native-checks.yaml | the external pointer owns the `zuar_handle` and frees it in an idempotent finalizer (`onexit = TRUE`); R owns the raw vector, kept alive by the pointer's protected slot; the handle owns its copy of the path |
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
| `archive_limits()` (tar and CFB paths) | per limit, design §6 | gap #23      |
