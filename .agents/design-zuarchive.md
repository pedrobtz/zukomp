# RFC 0076: `zuarchive`, ZIP, tar and Compound File containers

> **An appendix to [design-zukomp.md](design-zukomp.md) since
> 2026-12-30.** zuarchive 0.1.0 joined zukomp for 0.3.0
> ([zukomp#208](https://github.com/pedrobtz/zukomp/issues/208),
> design-zukomp.md decision 37). The text below is zuarchive's design as
> it stood at pedrobtz/zuarchive `756425b`, unchanged, so that a
> reference such as "zuarchive §7" still resolves. Where it names
> zuarchive's package, shared object, static library or paths, read the
> [section map](#section-map-2026-12-30). Issue numbers without an owner
> are zuarchive's (zuarchive#N).

Adopted from [RFC 0076](https://github.com/pedrobtz/packages/blob/3dd19d951b6ff5c9d123b82dab02f18654ce9ffb/rfcs/not-started/0076-zuarchive-zip-tar-and-compound-files.md)
on 2026-12-02. This file is the single source of truth for the design; the RFC
is now a pointer here.

- **Status:** Proposed. Promotes the base-layer sketch §4.2, which is
  deleted from `base-layer-candidates.md` in the same change. Each
  decision in §10 stays the maintainer's until the package repository
  records it.
- **Date:** 2026-11-18.
- **Packages:** `zuarchive` (not yet created; it is not in
  `tools::CRAN_package_db()` (25,809 packages) and there is no
  `pedrobtz/zuarchive` repository, both checked on 2026-11-18).
  `LinkingTo: zukomp`. No `Imports`. `Suggests: testthat (>= 3.2.0),
  withr`. ZIP through miniz as compiled into `zukomp`'s `libzukomp.a`
  (D1, revised 2026-12-02); nothing vendored. `Depends: R (>= 4.1)`
  (2026-12-02, Stage 1: a versioned `LinkingTo` needs a stated R, and
  4.1 is `zuxlsx`'s, the other `libzukomp.a` consumer).
  The tar and Compound File readers are the package's own C. MIT.
- **Source:** the default branches of `zukomp` (`ca31e8c`, 2026-11-12:
  `src/Makevars`, `.agents/roadmap.md` Stage 12b and its 2026-09-22
  review), `zuxlsx` (`src/cfb.c`, `src/cfb.h`, `configure`,
  `src/Makevars.in`), `zumime` (`src/zumime_zip.c`,
  `src/zumime_ole2.c`) and `anydoc` (`src/rust/Cargo.lock`), read on
  2026-11-18; the CRAN records of `zip` 3.0.2 and `archive` 1.1.14.
  Nothing has been built.

## Section map (2026-12-30)

Added by zukomp#208; not part of zuarchive's design.

<!-- markdownlint-disable MD013 -->
| zuarchive § | Status in zukomp | Now in zukomp |
| --- | --- | --- |
| 1. What zuarchive is (1.1 to 1.3) | Holds, for the archive layer | design-zukomp.md §1 (non-goals, amended), decision 37; `vignettes/archives.Rmd` |
| 2. Scope | Holds, for the archive layer | design-zukomp.md §1 |
| 3. Position in the `zu*` family | Superseded: zuarchive is part of zukomp, and zuxlsx links `libzukomp.a` alone ([zuxlsx#133](https://github.com/pedrobtz/zuxlsx/issues/133)) | design-zukomp.md §15 (*The archive layer*), §26 (note) |
| 4. Architecture | Holds; miniz is zukomp's own compilation, linked into `zukomp.so` and carried by `libzukomp.a` | design-zukomp.md §12, §15, decision 37; `src/zuar/`, `src/zuarchive.c` |
| 5. Public API | Holds. The R functions are zukomp's exports. The C interface is the same, with the names below | `R/archive.R`, `R/read.R`, `R/write.R`, `R/extract.R`, `R/limits.R`; `inst/include/zuarchive.h`, `inst/include/zuarchive-r.h` |
| 6. Hostile input | Holds | `tests/testthat/test-hostile.R`, `tests/testthat/fixtures-archive/hostile/`; `.agents/assurance.md`, rows "Archive: ..." |
| 7. Testing and validation | Holds, at the paths below; the CI jobs are zukomp's | `.agents/assurance.md`, rows "Archive: ..."; `CLAUDE.md` |
| 8. Relationship to `zumime` | Holds | (no change) |
| 9. Roadmap | Done at zuarchive 0.1.0; the merge is zukomp's | `roadmap-zuarchive.md`; `ROADMAP.md`, v0.3.0 items E and F |
| 10. Decisions | D1 to D6 hold, read as below | design-zukomp.md decisions 34, 36 and 37 |
| 11. Acceptance criteria for v0.1.0 | 1 to 3 hold. 4 reads "linked against `libzukomp.a`" (zuxlsx#133). 5 reads `zukomp.so`, which exports `R_init_zukomp` alone (`test-abi.R`) | design-zukomp.md §24, criteria 14 and 15 |
| 12. Open questions | Open | (no change) |
| 13. Sources and verification | Historical | (no change) |
<!-- markdownlint-enable MD013 -->

How the decisions read now:

- **D1.** The miniz is zukomp's own, so there is no second package to
  pin. The `configure` probe for `mz_zip_writer_add_read_buf_callback`
  is gone, since the writer is always built in. The two ZIP64 refusals
  in `src/zuar/zuar_zipw.c` stand.
- **D5.** zukomp has no `Imports`. A C consumer of `libzukomp.a` needs
  `LinkingTo: zukomp` alone and never loads zukomp
  (`tools/zuarchivelink`).
- **D6.** `src/zuar/zuar_codec.c` reaches the codecs through
  `zuar_int_codec_api()`. In `libzukomp.a` that is
  `zukomp_static_api()`'s const table, as D6 says. In `zukomp.so` it is
  the table over the live registry, the one `komp_decompress()` uses.

Names and paths:

<!-- markdownlint-disable MD013 -->
| In the text below | In zukomp |
| --- | --- |
| `zuarchive.so`, `R_init_zuarchive` | `zukomp.so`, `R_init_zukomp` |
| `libzuarchive.a`, `inst/lib/libzuarchive.a` | `libzukomp.a`, installed under `lib${R_ARCH}/`; no second library to link |
| `R_GetCCallable("zuarchive", "zuarchive_get_api")` | `R_GetCCallable("zukomp", "zuarchive_get_api")`; `ZUARCHIVE_ABI_VERSION` stays 1 |
| `useDynLib(zuarchive, .registration = TRUE, .fixes = "C_")` | routines registered by `R_init_zukomp` as `C_zuarchive_*` |
| `src/core/` | `src/zuar/` |
| `ctest/` | `ctest/zuar/` |
| `tools/fuzz/` | `fuzz/zuar/` |
| `tools/fixtures/` | `tools/zuar/fixtures/` |
| `tools/check-linking.sh`, `tools/check-linking.R`, `tools/check-symbols.sh` | `tools/zuar/`, run from zukomp's `tools/check-linking.sh` |
| `tools/alloc-exercise.R` | `tools/alloc/zuar-exercise.R` |
| `tools/ci/platform.sh`, zuarchive's workflows | zukomp's `tools/check-linking.sh` and workflows |
| `tests/testthat/fixtures/` | `tests/testthat/fixtures-archive/` |
| `tests/testthat/test-{abi,capi,codecs,conditions,ctest,limits,package}.R` | `tests/testthat/test-archive-*.R` |
| `R/conditions.R` | `R/archive-conditions.R` |
| `vignettes/zuarchive.Rmd` | `vignettes/archives.Rmd` |
| `roadmap.md` | `roadmap-zuarchive.md` |
<!-- markdownlint-enable MD013 -->

## 1. What zuarchive is

The family's container layer: the formats that hold named members,
one level above the byte codecs in `zukomp`. It reads and writes ZIP
and tar, and reads Compound File Binary ([MS-CFB], "OLE2"), member by
member, from a path or from bytes in memory, with every member path
sanitised before it can touch the file system.

```r
z <- archive_open("report.docx")
archive_list(z)                         # name, size, method, mtime, ...
xml <- archive_read(z, "word/document.xml")   # raw vector
archive_extract("pkg.tar.gz", exdir = tempdir())
archive_write("out.zip", files, mtime = "fixed")
```

> **Every archive the family meets, read with one bounded, hostile-input
> reader, and written so that the same inputs give the same bytes.**

### 1.1 What zuarchive is not

- Not a codec package. DEFLATE, gzip, zstd and LZ4 stay in `zukomp`;
  zuarchive calls them through `zukomp`'s static, R-free codec table in
  `libzukomp.a` (D6).
- Not `libarchive`. No RAR, 7z, ISO, cpio or xar. The `archive` package
  binds libarchive and is the answer for those.
- Not an Office reader. It returns `word/document.xml` or the
  `WordDocument` stream as bytes; what they mean is a consumer's job.
- No encrypted ZIP in 0.1.0. ZipCrypto and WinZip AES members are a
  classed refusal (§6), as `zumime` already detects them.

### 1.2 Where it sits among CRAN packages

| Package | ZIP | tar | CFB | System library |
| --- | --- | --- | --- | --- |
| `utils` | read, write | read, write | no | external `zip`, `tar` |
| `zip` 3.0.2 | read, write | no | no | none (miniz) |
| `archive` 1.1.14 | read, write | read, write | no | libarchive |
| `zuarchive` | read, write | read, write | read | none |

`zip` is the nearest. It answers "make or unpack a zip file" well and
is the right recommendation for that alone. What it does not give the
family is a C surface other packages can link, a tar or CFB reader, or
the hostile-input limits of §6.

### 1.3 The admission test

The family has three ZIP walkers and two CFB walkers today, each
written for one consumer:

| Code | Lines | Package | Does |
| --- | ---: | --- | --- |
| miniz `mz_zip_*` | vendored | `zukomp` | ZIP reader that `zuxlsx` links |
| `src/zumime_zip.c` | 306 | `zumime` | central directory scan |
| `src/cfb.c` | 397 | `zuxlsx` | CFB streams of encrypted workbooks |
| `src/zumime_ole2.c` | 143 | `zumime` | tolerant CFB directory scan |

And the next consumers need both formats at once. `anydoc` parity
(docx, pptx, odt, ods, odp, epub are ZIP; doc, ppt, xls are CFB), the
`zufmi` and `zuxbrl` RFCs (ZIP), `zak` (tar) and `dastash` export all
wait on a reader none of them should vendor again. The ZIP reader is
also the one part of `zukomp` its own 2026-09-22 review calls "the only
surface the family actually consumes", carried there as the exception
to `zukomp`'s ZIP non-goal.

## 2. Scope

0.1.0:

- **ZIP read:** central directory, ZIP64, stored and DEFLATE members
  through miniz; zstd (method 93) through `zukomp`. Member read to a raw
  vector, to a file, or streamed in chunks to a callback. CRC checked.
- **ZIP write:** stored and DEFLATE, ZIP64 when needed, entries in the
  order given, fixed or given mtimes, no extra fields that vary by host.
- **tar read and write:** ustar, plus pax and GNU long-name records on
  read; pax on write when a name needs it. Outer gzip, zstd or lz4
  through `zukomp`, detected from the bytes.
  *Decided 2026-12-03 (Stage 6):* read only: `archive_write()` writes
  plain tar. lz4 means the LZ4 frame format (magic `04 22 4D 18`); lz4's
  legacy frame, a stream that opens with a skippable frame, bzip2, xz and
  compress are not read. Only tar is read inside an outer compression: a
  gzip of a ZIP or a Compound File is no archive to zuarchive.
- **CFB read:** versions 3 and 4, the directory tree, streams by path
  (`"Root Entry/WordDocument"`), FAT and mini-FAT chains. `zuxlsx`'s
  `cfb.c` is the starting point.
- **Extraction safety:** §6.
- **C API:** §5.

Later: CFB write, encrypted ZIP read, tar sparse files.

## 3. Position in the `zu*` family

```text
zukomp (codecs) ──► zuarchive (containers) ──► zuxlsx, anydoc-native,
                                               zufmi, zuxbrl, zak, ...
zumime (sniffing) stays standalone: §10 D4
```

`zuarchive` takes `LinkingTo: zukomp` and links its static archive, as
`zuxlsx` does today: miniz's ZIP reader and writer and the codec table all
come from `libzukomp.a` (D1, D6). `zuxlsx` then links `libzuarchive.a`
for ZIP and CFB, and `libzukomp.a` underneath it, so a binary carries one
miniz. `zukomp` keeps the miniz archive APIs in its archive; this reverses
the proposal in pedrobtz/zukomp#131 (2026-12-02).

## 4. Architecture

- miniz's `mz_zip_reader_*` and `mz_zip_writer_*` for ZIP, linked from
  `libzukomp.a` (D1), with hidden visibility, so no `mz_` symbol is
  exported from `zuarchive.so` or from a consumer that links the static
  archive.
- Own C for tar (a few hundred lines; microtar, the sketch's choice, has
  no pax or GNU long names and is unmaintained, §10 D2).
- Own C for CFB, moved from `zuxlsx/src/cfb.c` with its fuzz harness
  and its rule that every sector number is checked before use.
- One handle type, an external pointer with a finalizer, holding either
  a path (read lazily) or an R raw vector it keeps alive.

## 5. Public API (proposed)

R:

- `archive_open(x, format = NULL, limits = archive_limits())`: a
  handle; `x` is a path or a raw vector, and the format comes from the
  bytes.
- `archive_format(x)`: `"zip"`, `"tar"`, `"cfb"` or `NA`.
  *Decided 2026-12-02 (Stage 1):* `x` is a path, a raw vector or a
  handle. Detection reads at most the first 512 bytes and looks only at
  the specifications' magic numbers at their offsets: ZIP `PK\3\4` or
  `PK\5\6` at 0 (APPNOTE.TXT 4.3.7, 4.3.16), Compound File
  `D0 CF 11 E0 A1 B1 1A E1` at 0 ([MS-CFB] 2.2), tar `ustar\0` or GNU
  `ustar  \0` at 257. ZIP and CFB are tried before tar, because a tar
  header starts with a member name of arbitrary bytes. A ZIP with a
  prefix (self-extracting) and a pre-POSIX tar are `NA`;
  `archive_open(format = )` opens them.
  *Decided 2026-12-03 (Stage 6), outer compression:* when the first 512
  bytes hold none of those magic numbers but start with gzip's `1F 8B`
  (RFC 1952 2.3.1), zstd's `28 B5 2F FD` (RFC 8878 3.1.1) or the LZ4
  frame's `04 22 4D 18`, the stream is decoded until it yields 512 bytes
  (or ends, or fails), and those are looked at for tar's magic alone:
  `"tar"` if it is there, `NA` otherwise (a ZIP or text inside, a
  pre-POSIX tar inside, a stream corrupt before its first block).
  `archive_format()` names the container and nothing else: no value says
  the tar was compressed, and `archive_list()` lists its members as it
  lists a plain tar's (`method` `"stored"`, `compressed` the bytes the
  decoded tar holds for the member). The plain magic numbers are tried
  first, so a ustar header wins over a compressor's magic at offset 0;
  a header with a valid checksum but no ustar magic (pre-POSIX) loses to
  it (see the tar reader in section 6). A path handle re-detects the
  same way at each use, so a file that turns from `.tar.gz` into
  `.tar.zst` is still the tar it opened, and one that turns into a gzip
  of anything else is `_format`.
- `archive_open()` handle, *decided 2026-12-02 (Stage 1):* a path is made
  absolute at open and reopened at each use, holding no descriptor
  between calls; each use re-detects the bytes and refuses with
  `_format` if they no longer match what open saw, `_not_found` if the
  file has gone. A given `format` must not contradict a detected one; it
  is accepted over bytes with no magic number. A raw handle keeps its
  vector alive through the external pointer's protected slot. A handle
  restored by `unserialize()` or `readRDS()` raises `zuarchive_error`
  (no subclass) when used.
- `archive_list(z)`: a data frame with `name`, `size`, `compressed`,
  `method`, `mtime`, `type` and `encrypted`.
  *Decided 2026-12-02 (Stage 2), ZIP:* one row per central directory
  entry, in its order, duplicates included. `name` is UTF-8: the stored
  bytes when they are well-formed UTF-8 (whether or not flag bit 11 says
  so), otherwise decoded as IBM code page 437, as APPNOTE.TXT appendix D
  and Go read it; the Info-ZIP Unicode path extra (0x7075) is not used.
  `size` and `compressed` are the declared byte counts (doubles).
  `method` is `"stored"`, `"deflate"`, `"zstd"`, `"aes"`, a few other
  APPNOTE names, or `"method <n>"`. `mtime` is a `POSIXct` in UTC: from
  the NTFS (0x000a), PKWARE Unix (0x000d), Info-ZIP Unix (0x5855) or
  extended timestamp (0x5455) extra field, the last present winning, as
  Go's `archive/zip` does; otherwise the MS-DOS date and time read as
  UTC wall-clock time (they carry no zone), out-of-range fields
  normalised as Go's `time.Date` does. `type` is `"file"`, `"directory"`
  or `"symlink"`, as Go's `Mode()`: Unix mode bits when the host is Unix
  (3) or macOS (19), the MS-DOS directory attribute for hosts 0, 11 and
  14, and a name ending in `/` is a directory. `encrypted` is flag bit 0
  or 6, or method 99.
  *Decided 2026-12-02 (Stage 4), Compound File:* one row per storage and
  stream, the root entry excepted, in pre-order: each storage's children
  in the order of its red-black tree ([MS-CFB] 2.6.4, by length of the
  UTF-16 name, then by the upper-cased names), each storage followed at
  once by what it holds. `name` is the path from the root entry's own
  stored name, joined with `/` ("Root Entry/WordDocument"), each
  component decoded from UTF-16LE (an unpaired surrogate becomes
  U+FFFD). A storage is a `"directory"` with size 0; a stream is a
  `"file"` with its declared size (version 3 ignores the high 32 bits,
  as [MS-CFB] 2.6.3 says; in version 4 they count). `compressed` equals
  `size`, `method` is `"stored"`, `encrypted` is `FALSE` (an encrypted
  Office document is ordinary streams to the container), and `mtime` is
  the entry's modified time (a FILETIME, UTC), `NA` when it is zero. A
  name that is empty, or holds U+0000 or `/` (which [MS-CFB] 2.6.1
  forbids, and which would break the path), is `_path`; a name length
  that is odd or outside 2 to 64 bytes is `_malformed`. A directory
  entry reached twice through sibling or child ids, an id past the
  directory, or a sibling of a type other than storage or stream is
  `_malformed`, so a cycle in the tree is refused rather than skipped
  (stricter than zuxlsx's `cfb.c`, which skipped sibling cycles).
  *Decided 2026-12-02 (Stage 5), tar:* one row per member in archive
  order, duplicates included. Every header is read at open as Go's
  `archive/tar` (go1.25.0) reads it: ustar, pax 'x' records (path,
  linkpath, size, mtime; an empty value keeps the header's own), GNU 'L'
  and 'K' long names (which win over a pax path, as in Go), star and V7
  headers, the pre-Go1.8 prefix fallback. `name` is the stored bytes
  when they are well-formed UTF-8, otherwise decoded as ISO 8859-1 (no
  field names a tar name's encoding; Latin-1 maps every byte, as code
  page 437 does for ZIP). `type` adds `"hardlink"` and `"other"`
  (*coordinator, 2026-12-02*) to the ZIP set: a '\0' or '0' type with a
  trailing slash is a directory, as in Go; devices, FIFOs, GNU 'D', 'V',
  'M' and unknown flags are `"other"`. Directories and links list size 0
  (header-only types carry no data whatever their size field says, as
  in Go). `compressed` is the bytes the archive holds for the member,
  `method` `"stored"`, `encrypted` `FALSE`. `mtime` is a `POSIXct` in
  UTC keeping a pax record's fraction (*coordinator*). A GNU sparse file
  (old 'S' or pax `GNU.sparse.*`) lists its expanded size with `method`
  `"sparse"` and is not read (`_format`); reading sparse maps is later
  work (§2). A global pax header ('g') is checked but neither listed
  nor applied; a pax or GNU record followed by no member, or by a 'g',
  is `_malformed` (Go ends cleanly; see §7). The link target is not a
  column: `archive_extract()` reads it internally. A header whose name
  field is empty is a member named `""`, as in Go (found by `fuzz-tar`):
  listed, never matched by `archive_read()` (an empty `name` is
  `_path`), and `_path` on extraction.
- `archive_read(z, name, as = "raw")`: a raw vector, or a string when
  `as = "text"`.
  *Decided 2026-12-02 (Stage 2):* `name` is compared byte for byte with
  the UTF-8 names `archive_list()` shows, after `enc2utf8()`; no case
  folding or Unicode normalisation. A name that more than one entry
  carries is `_malformed`: readers disagree on which one wins, so
  zuarchive picks none; listing still
  shows both. `as = "text"` returns the bytes as one string marked
  UTF-8, byte order mark included, and refuses with `_format` bytes that
  are not well-formed UTF-8 or contain NUL; no re-encoding is attempted,
  as no ZIP field names a member's encoding.
- `archive_stream(z, name, callback, chunk_size)`: the byte count,
  invisibly.
  *Decided 2026-12-02 (Stage 2):* every chunk but the last of a whole
  member is exactly `chunk_size` bytes. The CRC-32 is known only after
  the last byte, so on `_crc` the callback has seen the whole member;
  every condition carries `delivered`, the bytes the callback received
  (a member corrupt part-way stops at its last whole chunk). An error in
  the callback propagates unchanged. Each reader opens the archive and
  closes it within the call, under `R_UnwindProtect()`, so a callback
  error, an interrupt or an allocation failure frees everything and the
  handle reads again at once; a callback that releases its handle does
  not stop the stream, whose bytes the call itself keeps protected.
  *Decided 2026-12-02 (Stage 4), Compound File:* names are matched byte
  for byte as for ZIP. [MS-CFB] 2.6.4 compares names case-insensitively,
  so two paths equal once ASCII letters are folded are one name: reading
  either is `_malformed`, as a repeated ZIP name is. A storage reads as
  `raw(0)` and streams nothing. A stream's whole sector chain is
  checked before the first byte is handed over (every sector in range
  and in the file, no sector twice, the chain long enough for the
  declared size, and for a mini stream every mini sector inside the
  mini stream's declared size), so a broken chain is `_malformed` with
  `delivered = 0` and the callback is never called.
  *Decided 2026-12-02 (Stage 5), tar:* names match byte for byte; a
  repeated name is `_malformed`, as for ZIP. A directory or a link reads
  as `raw(0)` and streams nothing. A sparse file or an `"other"` member
  is `_format` before a byte. Every member's data was found wholly
  inside the input at open, so a truncated member refuses the archive
  before a byte is handed over; a file that shrinks while it is read is
  `_malformed`, the callback having received its last whole chunks.
  *Decided 2026-12-03 (Stage 6), a compressed tar:* each reader decodes
  the whole stream once at open, discarding it, before the headers are
  walked: a stream that is corrupt, cut short, or followed by bytes that
  do not start another member or frame is `_malformed`, and one whose
  checksum fails (gzip's CRC-32, a zstd or lz4 content checksum) is
  `_crc`, both before anything is listed or a byte handed over, with
  `delivered = 0`. gzip members and zstd or lz4 frames that follow one
  another are one stream, their bytes concatenated, as `gzip -d`, `zstd
  -d` and `lz4 -d` read them; zero bytes after the end are refused like
  any other bytes there. The walk and each member then decode again
  from the first compressed byte, forward only, so memory stays one
  input buffer and the codec's window whatever the archive's size, and
  the cost is about three decodes per `archive_read()`. A member is
  reached by skipping decoded bytes up to its data; extraction reads in
  archive order, so it starts over only for a hard link's copy.
- *Decided 2026-12-02 (Stage 2):* the readers' argument refusals: `z`
  not a handle, or `callback` not a function, is `zuarchive_error` (no
  subclass); a handle of a format this version does not read yet (tar
  until Stage 5; CFB until Stage 4, and for extraction still, see
  `archive_extract()`) is `_format`; `name` not a single
  non-`NA`, non-empty string is `_path`; `as` other than `"raw"` or
  `"text"` is `_format`; `chunk_size` not a whole number from 1 to
  `.Machine$integer.max` is `_limit` with `limit = "chunk_size"`.
- `archive_extract(x, exdir, members = NULL)`: the paths written.
  *Decided 2026-12-02 (Stage 3):* ZIP only, until Stage 5 adds tar;
  another format's handle is `_format`. *Decided 2026-12-02 (Stage 4):*
  a Compound File handle stays `_format` for extraction. Its names are
  UTF-16 and may hold control characters (`\001CompObj`,
  `\005SummaryInformation` are in every Office file), which Windows
  cannot create as file names and which the path rules below do not
  cover; mapping them is a design question for a later version, not a
  default to pick here. `archive_read()` and `archive_stream()` reach
  every stream. `x` is a
  handle or what `archive_open()` takes; `members` is `NULL` (all) or
  names matched byte for byte as `archive_read()` matches them (an
  unknown name is `_not_found`, a repeated or `NA` one `_path`). `exdir`
  is created if missing; a file there is `_path`. Every member to
  extract is checked before anything is written: its path (§6), then
  the per-member checks of `archive_read()` (limits, encryption,
  method). Files are created exclusively (`O_CREAT | O_EXCL`, `"wbx"` on
  Windows): nothing is overwritten, and anything already at a member's
  path, or a symbolic link among the directories above it, is `_path`
  (`ZUAR_E_EXISTS`). A member corrupt part-way (CRC, DEFLATE) stops the
  extraction: its partial file is removed, the members before it stay,
  and every condition carries `written`, the paths written before the
  failure. A failure to create a directory or write a file is
  `zuarchive_error` with no subclass. Returns, invisibly, `exdir` joined
  with each cleaned name, in archive order, directory members included.
  Times and permissions are not restored.
  *Decided 2026-12-02 (maintainer):* the signature becomes
  `archive_extract(x, exdir, members = NULL, links = FALSE)`, and the
  rule applies to every format. With `links = FALSE` every symbolic or
  hard link member, ZIP's included, is `_path` (Stage 3's behaviour).
  With `links = TRUE` a symbolic link is written only if its target,
  resolved from the member's directory, stays inside `exdir`; a hard
  link only if it names an earlier member of the same extraction.
  Absolute targets and targets escaping through `..` are `_path`
  whatever `links` says. *Decided 2026-12-02 (maintainer):* a hard link
  is extracted as a copy of the earlier member's bytes (no `link()`).
  *Decided 2026-12-02 (maintainer):* on Windows, with `links = TRUE`, a
  symbolic link whose creation fails for lack of privilege is `_path`
  naming the member and the missing privilege
  (`SeCreateSymbolicLinkPrivilege` or Developer Mode).
  *Decided 2026-12-02 (Stage 5), how:* tar handles extract as ZIP ones
  do; a Compound File handle stays `_format`. A link target is checked
  by `zuar_link_resolve()` (`src/core/zuar_path.c`): refused when empty
  or holding a NUL, a backslash, a leading `/` or a `:`; `..` only
  before the first name (a `..` after a name could climb out through
  that name if it is itself a link); no more leading `..` than the link
  has directories above it, and never `exdir` itself; with Windows'
  reserved and trailing-dot names refused there. The link is written
  with the target in that plain form. A ZIP symbolic link's target is
  its data, read through the same reader. A hard link's target is
  cleaned like a name and must be a file or hard link extracted earlier
  in the same call; its bytes are the source member's, read again. A
  member whose path runs through a link member (`dl` then `dl/x`) is
  `_path`, like a file needed as a directory. An `"other"` member is
  `_format`. Every check runs before anything is written; links are
  created last in archive order with the rest, by `symlink()`, or
  `CreateSymbolicLinkA` with the directory flag when the
  target is a directory member, on Windows.
- `archive_write(path, files, format, names, mtime, compression)`: the
  path.
  *Decided 2026-12-02 (Stage 3):* `archive_write(path, files, format =
  "zip", names = basename(files), mtime = "fixed", compression =
  "deflate")`, returning `path` invisibly. `format = "tar"` is `_format`
  until Stage 5. `files` are regular files (a directory is `_path`), read
  once each, in order; a file that changes size while read is
  `zuarchive_error`.
  *Decided 2026-12-04 (review, #50):* a device, FIFO or socket in
  `files` is `_path` too, refused before any file is opened (opening a
  FIFO blocks; `/dev/zero` measures 0 bytes and never ends); a link to a
  regular file is that file. Both writers then hold a source to its
  measured size alike: the ZIP writer probes for a byte past it after
  miniz is done, as tar's does, so a file measured empty that holds
  bytes is `ZUAR_E_READ` (`_not_found`), not an empty member. `names` must already be in the clean form §6
  defines, checked with the portable rules (no Windows device rule, so
  the same call works on every OS); a duplicate, an unsafe name, or one
  over 65535 bytes (the ZIP name field) is `_path`.
  *Decided 2026-12-04 (review, #54):* so is a name that is also the
  directory of another (`"a"` with `"a/b"`), in either format, because
  `archive_extract()` refuses such an archive whole; names that differ
  only in case or Unicode normalisation are still written, as the
  portable rules compare bytes.
  `mtime = "fixed"` stores 1980-01-01 00:00:00 (MS-DOS date `0x0021`, time 0), the
  earliest the format holds, so output depends on nothing but the bytes
  and names; `"file"` takes each file's modification time; a `POSIXct`
  of length 1 or `length(files)` is used as given.
  *Decided 2026-12-04 (review, #55):* `"file"` is `file.mtime(files)`
  through the same range checks, its refusal (`_format`) naming the file
  whose time the format cannot hold; it was missing until then.
  Times are stored as their UTC wall-clock time floored to an even
  second (the format's resolution); outside 1980-01-01 to 2107-12-31 23:59:58 they are
  `_format`. `compression` is `"deflate"` (miniz level 6; members of
  three bytes or fewer, and empty ones, are stored, as miniz does) or
  `"stored"`. Each entry has the UTF-8 flag (bit 11) and sizes in the
  local header (no data descriptor), version made by 0 (MS-DOS),
  external attributes 0, and no extra field but ZIP64's: no 0x5455
  extended timestamp, no Unix mode, so nothing host-dependent reaches
  the bytes. The archive is written to a temporary file beside `path`
  and renamed over it at the end, so a failure leaves `path` as it was.
  Same inputs, same bytes on every platform and locale, held by golden
  SHA-256 digests in the tests (the digests change if zukomp's miniz
  changes its DEFLATE output, a reason to re-record them knowingly).
  *Decided 2026-12-02 (maintainer):* `compression = NULL` is the
  default and means the format's own: DEFLATE for ZIP, none for tar. An
  explicit value the format cannot use is refused: `"deflate"` with tar
  is `_format` (the nearest subclass: the format lacks the feature);
  `"stored"` is accepted for both.
  *Decided 2026-12-02 (Stage 5), tar:* `format = "tar"` writes POSIX
  ustar, one header per member: mode 0644, uid and gid 0, empty user and
  group names, devmajor and devminor 0, typeflag '0', magic `ustar\0`
  version `00`, the checksum as six octal digits, NUL, space. A pax
  extended header ('x', named `././@PaxHeader`) goes before a member
  whose name is over 100 bytes or not ASCII (a `path` record) or whose
  size is 8 GiB or more (a `size` record); the ustar name field then
  holds the name's first 100 bytes cut at a character boundary. The
  prefix field is never used, so a name is either whole in the name
  field or in pax. The archive ends with two zero blocks and no padding
  to a 10240-byte record (GNU tar, bsdtar and `utils::untar()` read it).
  `mtime = "fixed"` is 1980-01-01 00:00:00 UTC, as for ZIP
  (*coordinator*); a given time is floored to whole seconds and must lie
  from 1970-01-01 to 2242-03-16 12:56:31 UTC (8^11 - 1, the 11 octal
  digits), otherwise `_format`. Names keep the 65535-byte bound of ZIP.
  The same temporary-file-and-rename route; golden SHA-256 digests hold
  the bytes.
- `archive_limits(...)`: the limits of §6.

C, through `R_RegisterCCallable` and a header in `inst/include`, and
the same functions in `inst/lib/libzuarchive.a` for consumers that, like
xlsxio, cannot take a function table: open from memory, list, find by
name, read whole, read by chunk, close; plus `cfb_stream()`.
*Decided 2026-12-03 (Stage 7), in zukomp's shape:*

- `inst/include/zuarchive.h` is standalone C99 (`<stddef.h>` and
  `<stdint.h>` only). It holds the statuses (`zuar_status`, the core's
  values, now defined there once and included by `src/core/zuar_core.h`),
  `zuar_format`, `zuar_entry_type`, `zuar_sink`, and the functions
  `zuar_archive_open_mem()`, `_open_path()`, `_close()`, `_format()`,
  `_count()`, `_entry_at()`, `_find()`, `_read()`, `_stream()`,
  `_cfb_stream()`, `_free_bytes()`, `_limits_default()`,
  `_abi_version()` and `zuar_status_string()`. The `zuar_` prefix is the
  core's; `zuarchive_` is taken by the `.Call` glue.
- Versioning as zukomp's: `ZUARCHIVE_ABI_VERSION` 1, bumped only on a
  break; a `zuarchive_api_v1` table led by `abi_version` and
  `struct_size`, appended to without a bump; `zuar_archive_limits` and
  `zuar_archive_entry` led by a `struct_size` the caller sets, refused
  (`ZUAR_E_ARG`) when smaller than the fields. `zuarchive_static_api()`
  returns the table from the archive; `zuarchive.so` registers one
  callable, `zuarchive_get_api(version)`, which `zuarchive_api()` in
  `inst/include/zuarchive-r.h` resolves (NULL for another version). Both
  are the same const table.
- Ownership: the caller owns a `zuar_archive` and frees it with
  `zuar_archive_close(&a)`, which sets `a` to `NULL`, so a second close is
  a no-op and a call after it is `ZUAR_E_CLOSED`; a use through another
  copy of the freed pointer cannot be detected and is documented. A memory
  archive borrows the caller's bytes (not copied); a path archive holds its
  file open until close, unlike the R handle, which reopens per use: a C
  consumer opens once and reads many members. Buffers from
  `zuar_archive_read()` and `cfb_stream()` are the caller's, freed with
  `zuar_archive_free_bytes()`; an empty member is a valid pointer.
- Semantics are the R readers': detection and the `format` rule of
  `archive_open()` (a contradicting format is `ZUAR_E_ARG`, no magic and
  no format `ZUAR_E_UNSUPPORTED`), the limits (`NULL` for
  `archive_limits()`' defaults), the member checks, the chunking, names
  byte for byte. `cfb_stream()` reads a stream whole by its path below the
  root entry ("EncryptionInfo"), matched byte for byte as `archive_read()`
  matches, where zuxlsx's `cfb.c` folded ASCII case; Office writes these
  names exactly.
- Threads: no function calls R, prints, aborts or jumps; one archive per
  thread at a time.
- *Decided 2026-12-04 (review, #56), fork:* the readers read a path
  archive with `pread()` (`zuar_read_at()` in `src/core/zuar_fs.h`), never
  seek then read, so an archive opened before `fork()` reads right in
  parent and child alike: they share the descriptor, and with it the
  offset a seek moves. Positioned reads were chosen over reopening in the
  child or refusing there, because they need no state and cost nothing;
  Windows, with no `fork()`, keeps seek and read.
- *Decided 2026-12-04 (review, #48), re-entry:* a sink must not call
  back into the archive feeding it, since each reader streams through
  buffers of its own (a nested call freed or overwrote them: a use after
  free, or a Compound File stream returning the wrong bytes with
  `ZUAR_OK`). While a stream runs, `_read()`, `_stream()`,
  `_cfb_stream()`, `_member_open()` and `zuar_member_read()` on that
  archive return `ZUAR_E_BUSY` (status 26, appended to the enum, no ABI
  bump) and do nothing; `zuar_archive_close()` sets the caller's pointer
  to `NULL` and frees the archive when the stream returns. Refusing was
  chosen over per-call buffers because a close from a sink would still
  free the reader under the stream. The cost: a sink that leaves by
  `longjmp` leaves the archive busy, and its close cannot tell that from
  a close inside a sink, so the archive is not freed; nothing in the
  package or zuxlsx jumps out of a sink, and the header says to stop a
  stream by returning nonzero.

*Decided 2026-12-03 (Stage 8, maintainer), a pull reader:* zuxlsx's
xlsxio suspends Expat after each row and pulls the next bytes of a member
only when its caller asks for the next row, so it needs a member it reads
from, a piece at a time; `zuar_archive_stream()` pushes a whole member
into a sink in one call and cannot serve that. Of the options put to the
maintainer (a pull reader here; zuxlsx keeping miniz's archive API for
ZIP; reading each member whole), the maintainer chose the pull reader.

- `zuar_archive_member_open(a, index, &m)`, `zuar_member_read(m, buf, cap,
  &got)` and `zuar_member_close(&m)`, appended to `zuarchive_api_v1`
  (`member_open`, `member_read`, `member_close`) without a version bump;
  `zuarchive_api()` in `zuarchive-r.h` already accepts a table at least as
  large as it knows.
- Open runs the member's checks as `zuar_archive_read()` runs them, with
  the same statuses. A read fills `buf` with `cap` bytes, or fewer only at
  the end once the member is known whole (decoded to exactly its declared
  size). `got` 0 with `ZUAR_OK` is the end, and so is every read after it.
- What a caller has received before a failure: a ZIP member's CRC-32 is
  compared on the read that finds no more bytes, which returns `ZUAR_OK`
  with 0 or `ZUAR_E_CRC`, so on `ZUAR_E_CRC` every byte has been handed
  over, as the push stream hands its sink every byte first. Any other
  failure hands over nothing from the failing read, and is sticky. A
  DEFLATE stream that breaks after producing output hands over the whole
  pieces before the damage, then fails: the same bytes the push stream
  delivers at the same chunk.
- The ZIP member decoder (stored, DEFLATE through tinfl, Zstandard
  through zukomp's table) became resumable state in `zuar_zip_member`;
  `zuar_zip_stream()` is now a loop over it, so the two cannot drift.
  Zstandard decodes in 32 KiB windows whatever the caller's pieces, since
  the decoder's failing call discards what it wrote: what is handed over
  before a failure then does not depend on the piece size (found by
  `tools/fuzz/zip.c` on #36, `fuzz/zstd-cut-*.zip`).
  Every limit is enforced on open, as before, and `max_ratio` and the
  declared size bound the decoder as before.
- tar: a member is read where it lies, by position; in a compressed tar
  through the archive's one decoder, which an earlier position rewinds.
  Compound File: the stream is read whole at open, its chain checked as
  `zuar_archive_read()` checks it, then handed out in pieces, so it costs
  its size in memory; Compound Files are small, and their consumers read
  streams whole anyway.
- Lifecycle: several members, of one archive or several, may be open at
  once, each with its own state, interleaved with `zuar_archive_read()`.
  `zuar_member_close()` sets the pointer to `NULL`; a second close is a
  no-op and a read through it `ZUAR_E_CLOSED`. Closing the archive first
  detaches its open members (it keeps a list), frees what they hold of
  it, and their reads become `ZUAR_E_CLOSED`; each member is still closed
  by its owner.
- Names: zuarchive keeps comparing names byte for byte (§5 above). OPC's
  case-insensitive part names and a Compound File's ASCII-folded stream
  names are the consumer's to resolve, over `zuar_archive_entry_at()`;
  zuxlsx does both.

*Decided 2026-12-03 (Stage 8, maintainer), paths are UTF-8 on Windows:*
`zuar_archive_open_path()` takes a UTF-8 path on every system. On Windows
the core converts it with `MultiByteToWideChar(CP_UTF8,
MB_ERR_INVALID_CHARS, ...)` and opens it with `_wfopen()`, as miniz did;
elsewhere it hands the bytes to `fopen()`. The reason: under R 4.1 on
Windows the native encoding is the ANSI code page, so a narrow `fopen()`
cannot open a name outside it, which zuxlsx could open while miniz opened
its workbooks.

- One rule for every path the core touches (`src/core/zuar_fs.h`): the
  readers, the detection read, both writers and their sources, and
  extraction's `_wmkdir()`, `_wstat64()`, `_wremove()` and
  `CreateSymbolicLinkW()` in `zuar_path.c`. The core stays R-free.
  *Decided 2026-12-31 (#237):* `zuar_path.c` sets `_WIN32_WINNT` to
  `0x0600` (Vista) before its first header, because `<winbase.h>`
  declares `CreateSymbolicLinkW()` only from there and rtools40 (R 4.1)
  defaults to `0x0502`. The x64 build already imported it, so the floor
  is not new; R 4.1's i386 build failed to link without it.
- The C interface refuses a path that is not well-formed UTF-8 (RFC 3629)
  with `ZUAR_E_ARG` before opening anything, on every system, so the
  contract does not depend on where the conversion would fail. Inside the
  core, an ill-formed path on Windows fails to open (`errno` `EILSEQ`,
  so `ZUAR_E_OPEN`, or `ZUAR_E_WRITE` when creating).
- The R glue hands the core `Rf_translateCharUTF8()` on Windows and
  `Rf_translateChar()` (native) elsewhere, and `archive_open()` and
  `archive_extract()` no longer call `enc2native()`, which loses such a
  name on R 4.1 for Windows. Native rather than UTF-8 on other systems: a
  file name there is bytes, and in a locale that is not UTF-8 the file
  system's are the native ones, which is what R's own file functions
  pass. A C consumer passes UTF-8, which is the same in a UTF-8 locale.
- *Decided 2026-12-04 (review, #49 and #51), member names in other
  locales:* a member name (to write, to read, to select for extraction,
  a link target) reaches C as UTF-8 through `as_utf8()` in `R/paths.R`,
  never `enc2utf8()`, which in a locale that is not UTF-8 turns a byte it
  cannot convert into the text `<c3>` and so stored or looked up another
  name, silently. A string marked UTF-8 or latin1 is taken as marked; a
  native one is converted from the locale's encoding, and where that
  fails (the C locale's ASCII has no byte above 127) its bytes are taken
  when they are well-formed UTF-8, as a file system holds such a name
  (`utils::tar()` keeps them too); anything else is `_path`. Extraction
  writes a member under the UTF-8 bytes of its name in every locale (so
  an archive extracts to the same names everywhere), and in a locale
  that is not UTF-8, off Windows, returns such a path as a native string
  holding those bytes, which R's file functions pass on unchanged, so
  `file.exists()` finds what was written; a UTF-8 string there would be
  translated to the native encoding first and name another file, and
  `"bytes"` is refused by `file.exists()`. The alternative, writing
  native names, would refuse every non-ASCII member in the C locale.

## 6. Hostile input

Every reader treats its input as hostile, as `cfb.c` and `zukomp` do:

- **Limits**, all in `archive_limits()`: `max_entries`, `max_member`
  (uncompressed bytes of one member), `max_total`, `max_ratio`
  (compressed to uncompressed), `max_name` bytes. A ZIP whose central
  directory declares more than the file can hold is malformed before
  anything is inflated.
  *Decided 2026-12-02 (Stage 1), units, ranges and defaults:*
  `max_entries` members, whole, 1 to `.Machine$integer.max`, default
  1e6; `max_member` and `max_total` uncompressed bytes, whole, 1 to
  2^53 (a double holds every whole number to there, so a value past
  `.Machine$integer.max` is accepted and reaches C unchanged), defaults
  1 GiB (zukomp's `max_output`) and 4 GiB; `max_ratio` uncompressed
  over compressed bytes of one member, not necessarily whole, 1 to
  `.Machine$integer.max`, default 1000 (DEFLATE tops out near 1032:1);
  `max_name` bytes, whole, 1 to `.Machine$integer.max`, default 4096.
  `NA`, `NaN`, zero-length, non-numeric, infinite, fractional where
  whole, and out-of-range values are refused with `_limit`. No "no
  limit" value: a caller who wants none passes the upper bound.
  *Decided 2026-12-02 (Stage 4), on a Compound File:* `max_entries`
  counts the rows `archive_list()` returns (storages and streams, not
  the root entry or unused entries); `max_name` the bytes of the UTF-8
  path, root entry's name included; `max_total` the sum of the streams'
  declared sizes; `max_member` the declared size of the stream read.
  All are checked at open, as for ZIP, except `max_member`, checked
  before the stream's first byte. `max_ratio` does not apply: nothing is
  compressed.
  *Decided 2026-12-02 (Stage 5), on tar:* `max_entries` counts the
  members `archive_list()` returns (pax, GNU and global records are not
  members); `max_name` the bytes of the UTF-8 name after pax and GNU
  records apply; `max_total` the sum of the listed sizes (a sparse
  file's expanded size; 0 for directories and links). All three are
  checked as the walk reaches each member at open; `max_member` against
  the member's size before its first byte. `max_ratio` does not apply:
  nothing is compressed. A pax header or GNU long-name record over 1 MiB
  (Go's `maxSpecialFileSize`) is `_malformed`, whatever the limits.
  *Decided 2026-12-03 (Stage 6), on a tar in gzip, zstd or lz4:*
  `max_total` also bounds every byte the codec yields (the decoded tar
  whole: headers, padding, the end blocks, as well as the members), and
  `max_ratio` those bytes over the compressed input's. Both are checked
  as the bytes are decoded, against the stream's running count, so a
  bomb stops where it crosses the bound and the answer does not depend
  on how the input is cut; refusals are `_limit` with `limit =
  "max_total"` or `"max_ratio"`, at open, before anything is read. The
  decoded count, not the members' sum, is what costs time, so it is what
  is bounded; it is never smaller than the sum, so the plain-tar check
  still holds. `max_entries`, `max_name` and `max_member` count as for a
  plain tar. zukomp's own `max_output` and `max_ratio` are not used: its
  ratio is checked per call, so its answer would depend on the input
  buffer's size.
- **Paths:** extraction refuses `..` components, absolute paths, drive
  letters, NUL bytes and backslashes treated as separators; symlinks
  and hard links in tar are refused unless asked for, and never point
  outside `exdir`. Duplicate names are an error on extract.
  *Decided 2026-12-02 (Stage 3), the path rules:* one cleaner in C,
  `zuar_path_clean()` (`src/core/zuar_path.c`), used by extraction and,
  for names given to it, by the writer. A name is split on `/`; empty
  and `.` components are dropped. Refused, with the reason in the
  condition: empty once cleaned, a NUL byte, a backslash, a leading `/`,
  any `:` (a drive letter, a drive-relative `C:x`, an NTFS stream; on
  every OS, so an archive extracts on all or none), a `..` component;
  and when extracting on Windows, a component that is a device name
  (`CON`, `PRN`, `AUX`, `NUL`, `COM1`-`COM9`, `LPT1`-`LPT9`, with any
  extension, case-insensitive, as Go's `isReservedName`) or that ends in
  `.` or a space. Two members cleaning to one path are `_path` on
  extract (on read, a repeated name stays `_malformed`), and so is a
  file member whose path another member needs as a directory, and a
  symbolic link member (ZIP symlinks are not extracted; tar's are
  Stage 5's). Directories are created one component at a time and each
  checked with `lstat()`: a link or file in the way is `_path`. On a
  case-insensitive file system two names differing in case are caught by
  the exclusive create of the second.
  *Decided 2026-12-04 (review, #47):* Windows has no `lstat()`, and
  `_wstat64()` follows links, so there a component is a directory only
  when `GetFileAttributesW()` says so without
  `FILE_ATTRIBUTE_REPARSE_POINT`: a symbolic link or junction among the
  directories is `_path`, as on POSIX. This is also what stops a tar's
  links meeting on a case-folding file system (`a/b/c/x -> ../../y`, then
  `A/B/C/X/l2`): the folded `X` is the link, refused before anything is
  written through it, so R's byte comparisons need no case folding.
- **Conditions:** `zuarchive_error` with subclasses `_format`,
  `_malformed`, `_encrypted`, `_limit`, `_path`, `_crc`, `_not_found`,
  matching the vocabulary `anydoc` exposes, so a document converter can
  map them one to one.
  *Decided 2026-12-02 (Stage 1):* no further subclasses; argument
  refusals take the nearest one. `x` that is not a single path or a raw
  vector, is `NA` or empty, or names a directory is `_path`; a missing
  or unreadable file is `_not_found`; bytes of no known format, a
  `format` other than the three, or one contradicting the bytes is
  `_format`; a bad `archive_limits()` value or `limits` not made by it
  is `_limit`. Conditions are raised by one internal helper,
  `zuarchive_abort()`, in base R (D5: no cli or rlang); C returns
  status codes.
  *Decided 2026-12-04 (review, #52):* a status the R layer has no words
  for (the core's `ZUAR_E_ARG`, a code it does not know) is a bug in
  zuarchive, and is raised as `zuarchive_error` with no subclass saying
  so, not a bare `stop()`, so a caller's handler sees every refusal; out
  of memory stays R's own error.
- *Decided 2026-12-02 (Stage 2), the ZIP reader:* miniz (from
  `libzukomp.a`) finds and walks the central directory, ZIP64 included;
  zuarchive's `src/core/zuar_zip.c` does the rest. A path and a raw
  vector go through the same reader (miniz's user-read callback), so
  the two routes cannot differ. Bytes before the archive (a
  self-extracting stub, Go's `test-prefix.zip`) are allowed: offsets are
  shifted by the prefix miniz measures. Where each check sits:
  - at open, for every reader (`archive_list()` too): `max_entries`;
    `max_name` against the stored name bytes; `max_total` against the
    sum of the declared uncompressed sizes; a NUL in a name (`_path`);
    every local header plus its declared compressed size lying before
    the next local header and before the central directory, so
    overlapping members (the "better zip bomb") and a central directory
    that declares more than the file holds are `_malformed` before
    anything is inflated; no end of central directory record, or a
    central directory miniz cannot walk, is `_malformed`, an encrypted
    central directory (flag bit 13) `_encrypted`;
  - per member, before any byte is inflated: encryption (`_encrypted`),
    then a method other than stored, DEFLATE or Zstandard (93, read since
    Stage 6), or flag bit 5 (patch data), as `_format`, then
    `max_member` against the declared size, a stored member whose two
    sizes differ (`_malformed`), then `max_ratio`, declared
    uncompressed over declared compressed bytes;
  - while reading: the local header's signature and its name and extra
    fields within the member's bounds; inflating never hands over more
    than the declared size (a member that inflates past it, or ends
    short of it, is `_malformed`); the CRC-32, computed as bytes are
    handed over, is compared at the end (`_crc`).
  Data descriptors are not read: the central directory's sizes and CRC
  are the ones used.
  *Decided 2026-12-03 (Stage 6), method 93:* Zstandard (RFC 8878)
  through zukomp's decoder: one or more frames (skippable ones included)
  that fill the member's compressed bytes exactly; bytes after the last
  frame, a frame cut short, or output past the declared size (refused
  before it is handed over, as for DEFLATE) are `_malformed`. A frame's
  own content checksum that fails is `_malformed` too, not `_crc`:
  `_crc` stays the ZIP's CRC-32, checked after every byte, and the
  failing frame's last bytes are never handed over. `max_ratio` is the
  declared sizes' ratio, as for DEFLATE. Method 20, the number early
  7-Zip zstd builds used before APPNOTE assigned 93, is not read. A failed allocation in the
  reader is an error with the message "zuarchive: out of memory"
  (no subclass, like R's own).
- *Decided 2026-12-02 (Stage 4), the Compound File reader:*
  `src/core/zuar_cfb.c`, adapted from `zuxlsx`'s `src/cfb.c`
  (ffcb83de). A path and a raw vector go through the same reader, one
  `read_at()` over a memory buffer or a `FILE *`. At open: the header
  (signature, byte order, version 3 with 512-byte sectors or 4 with
  4096, mini sector shift 6, cutoff 4096), the DIFAT and FAT, the
  directory chain, the mini-FAT chain (a start of `FREESECT` means
  none) and the root entry's chain, which holds the mini stream; each
  chain walked once with a bitmap, so a loop or a sector past the file
  is `_malformed`. The root entry must be type 5, the mini stream's size
  no larger than the file; each stream's declared size no larger than
  the file. A sector the bytes do not wholly hold is unreadable: a
  truncated last sector is not padded with zeros. A stream's child id
  is ignored.
  *Decided 2026-12-04 (review, #53):* no two streams share a sector, as
  no two ZIP members may overlap. At open, after the tree, every regular
  sector is claimed by at most one of the directory's chain, the
  mini-FAT's, the mini stream's and the chains of the streams of 4096
  bytes or more, and every mini sector by at most one smaller stream; a
  sector claimed twice is `_malformed`, so N streams aliasing S bytes
  cannot hand over N x S (bounded until then only by `max_total`). A
  stream's chain is followed here only as far as its size needs and
  while it holds: one that leaves the file, loops or ends early is still
  refused when that stream is read, so such a file lists as before. Each
  sector is visited once, so the check costs no more than the file.
- *Decided 2026-12-02 (Stage 5), the tar reader:* `src/core/zuar_tar.c`,
  zuarchive's own C following Go's `archive/tar` reader. A path and a
  raw vector go through one `read_at()`, as for Compound Files. At open,
  every header: the checksum (unsigned or signed sum, as Go), every
  numeric field (octal, or GNU base-256 within 63 bits; a negative size
  is `_malformed`), each pax record's length and `key=value` form (no
  NUL in a key; a NUL in a path, link path or `GNU.sparse.name` is
  `_path`, found by `fuzz-tar` for the last), the member's
  data wholly inside the input (a member cut short is `_malformed`; the
  padding after the last one may be cut, as Go allows), the end: EOF at
  a block boundary or a zero block ends the archive, but a zero block
  followed by a non-zero one, or a partial block, is `_malformed`. Input
  that starts with the magic number of gzip, bzip2, xz, zstd, lz4 or
  compress and is not a tar header is `_format` ("compressed") before
  Stage 6 (*coordinator*). A repeated name is `_malformed` on read and
  `_path` on extract.
  *Decided 2026-12-03 (Stage 6):* gzip, zstd and lz4 are decoded
  (`src/core/zuar_codec.c`, as described under `archive_stream()`
  above); bzip2, xz and compress stay `_format`. The reader decodes when
  the input starts with one of the three magic numbers and its first
  block is not a ustar, GNU or star header (a checksum that holds and
  `ustar` at offset 257); a pre-POSIX header that starts with such a
  magic number is decoded, not read as tar. Its checksum is all that
  tells it from compressed bytes, and the signed sum Go accepts is met by
  compressed bytes by chance: R's `gzfile()` output for 8 MiB of zeros
  passed it and was read as a one-member tar of size 0 until this rule
  (the bomb test in `test-limits.R`).

## 7. Testing and validation

- Round trips: write, read with `utils::unzip()`, `zip::unzip()`, and
  system `tar`/`bsdtar` in CI; read what each of them writes.
- Corpora: the Info-ZIP and Go `archive/zip` test files (licences to be
  checked), the Go `archive/tar` testdata, the zip-bomb and path
  traversal samples from public research, and `zuxlsx`'s OLE2 fixtures.
- Differential: list and read every member with both zuarchive and
  `zip`/`archive`, compare names, sizes and bytes.
- Fuzzing with `zufuzz` for each reader, with an oracle beyond "no
  crash": a read member's CRC must match, a refused input must raise a
  classed condition.
- `tools/check-linking.sh` in the `zukomp` Stage 12b pattern: a fixture
  package that links `libzuarchive.a` with no `Imports`.
  *Decided 2026-12-03 (Stage 7), how a consumer links:* `libzuarchive.a`
  holds zuarchive's own objects only (the core, compiled once for
  `zuarchive.so` and archived), not `libzukomp.a`. A consumer links
  `<zuarchive>/lib${R_ARCH}/libzuarchive.a` and then
  `<zukomp>/lib${R_ARCH}/libzukomp.a`, in that order (a one-pass linker
  takes from an archive only what is undefined when it gets there), each
  resolved by its `./configure` with `system.file("lib",
  .Platform$r_arch, package = ...)`, as zuarchive resolves zukomp's;
  `LinkingTo: zuarchive` alone, since `zuarchive.h` needs no zukomp
  header. Merging zukomp's objects in would put a second miniz in a
  binary that links both (zuxlsx). The cost: zuarchive must be rebuilt
  when zukomp's archive changes, as any `LinkingTo` consumer is.
  `tools/zuarchivelink` is that consumer, `tools/check-linking.sh` runs
  it on macOS, Windows and Ubuntu (`tools/ci/platform.sh`,
  `platforms.yaml`), and `tools/check-symbols.sh --archive` holds every
  global the archive defines to `zuar_` or `zuarchive_`.

Oracles, chosen per boundary on 2026-12-02 when the roadmap was written:

<!-- markdownlint-disable MD013 -->
| Boundary | Oracle | Brings |
| --- | --- | --- |
| ZIP read | differential with `zip::zip_list()` and `zip::unzip()`; Go `archive/zip` testdata | `zip` in `Suggests`; BSD-3 corpus |
| ZIP write | read back by `utils::unzip()`, `zip::unzip()`, `unzip -t`, `bsdtar`; golden SHA-256 | system tools in CI |
| Extraction paths | traversal corpus from `tools/fixtures/`, nothing written outside `exdir` | none |
| CFB read | Python `olefile` over the same fixtures; `zuxlsx`'s OLE2 fixtures | Python in CI |
| tar read | Go `archive/tar` testdata expectations; `utils::untar()` | BSD-3 corpus |
| tar write | read back by `utils::untar()`, GNU tar, `bsdtar` | system tools in CI |
| Outer codecs | system `gzip`, `zstd`, `lz4` output read to the plain tar's members | system tools in CI |
| ZIP method 93 | the stored twin of the same members; the frames `zstd` wrote | system `zstd` |
| C API | a fixture package linking `libzuarchive.a` gets `archive_read()`'s bytes | none |
| C API, pull | every fixture member pulled in pieces of 1, 7, 4096, 65536 bytes and whole equals `archive_read()` or gives its refusal class; what a refused member hands over equals the push stream's at the same chunk (2026-12-03, Stage 8) | none |
<!-- markdownlint-enable MD013 -->

The Info-ZIP corpus is used only if its licence allows redistribution.

*Decided 2026-12-02 (Stage 2), the ZIP read oracle's listed
differences.* Go's `archive/zip` testdata (go1.25.0) is checked against
the answers its own `reader_test.go` gives, and every corpus file is
read with `zip::zip_list()` and `zip::unzip()` too. Where zuarchive
differs, and why:

- `comment-truncated.zip`: Go refuses it (a second end record before the
  last); zuarchive, like miniz and the `zip` package, uses the last
  record and reads its one member.
- `test-badbase.zip`, `test-baddirsz.zip`: Go repairs a wrong central
  directory offset or size; zuarchive refuses both with `_malformed`, as
  the `zip` package does. Repairing means guessing at bytes the archive
  does not describe.
- `readme.notzip`: refused by both, `_malformed` here (no end record).
- `utf8-osx.zip`: the name is UTF-8 without flag bit 11; zuarchive
  decodes it as UTF-8, as Go does, where the `zip` package reads code
  page 437.
- `dupdir.zip`, `zip-empty.zip`: compared with `zip::zip_list()` only;
  `zip::unzip()` cannot extract them.
- The Info-ZIP corpus is not used: its licence terms for redistribution
  were not established; the Go corpus and the hostile fixtures cover its
  cases (ZIP64, data descriptors, extra-field times, prefixes).
- *Decided 2026-12-02 (Stage 4), the Compound File read oracle's listed
  differences.* Every file under `fixtures/cfb/` (the two trees and
  `zuxlsx`'s five) is listed and read by Python's `olefile` 0.47 with
  `raise_defects = DEFECT_INCORRECT` and compared entry by entry: name,
  type, size, time and bytes. They agree on all; the one stream
  `olefile` refuses (`EncryptionInfo` in `encrypted-agile.xlsx`, under
  the cutoff but in regular sectors) zuarchive refuses too. Each hostile
  `cfb-*.cfb` is offered to `olefile` as well; it refuses all but six,
  which it reads around, where zuarchive refuses:
  `cfb-dir-loop.cfb`, `cfb-fat-loop.cfb` and `cfb-minifat-cycle.cfb`
  (`olefile` reads as many sectors as the size needs and does not
  notice the chain loops back); `cfb-fat-count.cfb` (it trusts the
  DIFAT over the header's FAT count); `cfb-nul-name.cfb` and
  `cfb-slash-name.cfb` (it accepts the characters [MS-CFB] 2.6.1
  forbids). `olefile` is installed from apt in the coverage job, the
  one job that requires it (`ZUARCHIVE_SYSTEM_TOOLS=required`);
  elsewhere the comparison is skipped with the reason.
- *Decided 2026-12-03 (Stage 6), the codec oracles.* Every Stage 5
  reference tar (`fixtures/tar/`) is compressed by the system's `gzip
  -n`, `zstd` and `lz4` (`fixtures/codecs/`, PROVENANCE) and must list
  and read exactly as the plain tar does, by all four readers; the tools
  are run again where present (`ZUARCHIVE_SYSTEM_TOOLS=required` in the
  coverage job), and R's own `gzfile()` is a fourth writer. The
  concatenation rule is held by gnu.tar cut in two, each half
  compressed alone and the outputs joined. No tool on the machine that
  made the fixtures writes ZIP method 93 (Info-ZIP zip 3.0 has no zstd;
  7-Zip was not installed), so `codecs/zstd.zip` is built by
  `helper-zipbuild.R` around the frames the system's `zstd` wrote for
  each member, beside `zstd-stored.zip`, the same members stored; the
  test also decodes each payload with `zstd -d`. No difference from the
  tools is listed: where they read, zuarchive reads the same bytes; what
  zuarchive refuses that a tool would read around (bytes after the
  stream, zeros included) is the design's refusal.
- The fuzz harness, `tools/fuzz/zip.c`, runs under libFuzzer through
  r-actions' `fuzz.yml` (the portfolio's required `fuzz` check) rather
  than `zufuzz`; its oracle is as above plus: what is delivered matches the declared size and CRC
  computed independently, never exceeds the declared size, and two
  chunkings agree.
  *Decided 2026-12-03 (Stage 8):* and the pull reader, at piece sizes
  taken from the input, returns the push stream's status, hands over a
  prefix of the push stream's bytes (all of them on success and on
  `ZUAR_E_CRC`), returns a short piece only at the end, and repeats its
  status after the end.
  *Decided 2026-12-02 (Stage 4):* `tools/fuzz/cfb.c`, a second job of
  the same workflow, whose oracle is: every status from the set the
  reader may return; each path well-formed UTF-8 starting with the root
  name; a storage's size 0 and a stream's no larger than the input;
  `find` agreeing with the case-folded duplicate rule; three chunkings
  (whole, 1 byte, 61 bytes) delivering the same bytes, exactly the
  declared size on success and none on `_malformed`; the total within
  `max_total`; and `max_entries` and `max_total`, reopened at the found
  count and one below it, passing and refusing.

## 8. Relationship to `zumime`

`zumime` reads only the head and tail of a file and must say something
about a truncated one. A full reader refuses truncation. The two walkers
answer different questions, so `zumime` keeps its own (§10 D4).

## 9. Roadmap

The stages, their order and exit criteria are in [roadmap.md](roadmap.md).

## 10. Decisions

- **D1.** ZIP stays on miniz rather than a rewrite: `zukomp` already
  pins and patches it, and xlsxio is written against its API.
  *Decided 2026-12-02 (maintainer):* zuarchive links the miniz in
  `libzukomp.a` rather than vendoring a second copy, so one pin and one
  set of patches serve the family. zukomp 0.2.0 ships the reader; the
  writer is pedrobtz/zukomp#174, needed before Stage 3 of the roadmap.
  *Decided 2026-12-02 (Stage 3):* the writer comes from zukomp's
  development version (0.2.0.9000, pedrobtz/zukomp#175, installed with
  `remotes::install_github("pedrobtz/zukomp")`, hence `Remotes:`).
  Its version number does not tell the two builds apart, so `configure`
  looks for `mz_zip_writer_add_read_buf_callback` in `libzukomp.a` and
  stops with that advice when it is missing. Reading miniz's writer
  found two ZIP64 defects: it switches to ZIP64 only past, not at,
  `0xFFFFFFFF` bytes and `0xFFFF` entries, and its central directory
  ZIP64 extra field is composed wrongly when an entry's uncompressed
  size is at least `0xFFFFFFFF` but its compressed size is not, and the
  local header offset is too (and when only the compressed size is). So
  `src/core/zuar_zipw.c` decides ZIP64 up front, for the whole archive,
  when there are `0xFFFF` or more members, any size reaches
  `0xFFFFFFFF`, or the worst-case total (DEFLATE's bound plus headers)
  could; and it refuses, as `_format` (`ZUAR_E_UNWRITABLE`), an entry
  whose sizes and offset fall in the layouts miniz writes wrongly,
  rather than write a broken archive. Both are worth an issue on
  zukomp; until fixed there, the refusal stands.
- **D2.** tar is own C, not microtar: pax and GNU long names are
  required to read what GNU tar and R's own `tar()` write.
- **D3.** CFB is in scope. Without it every legacy Office reader (doc,
  ppt, xls) would vendor a third copy.
- **D4.** `zumime` keeps its truncation-tolerant sniffing walkers and
  does not depend on zuarchive.
- **D5.** No `Imports`, so linking consumers never load it.
- **D6.** *Decided 2026-12-02 (maintainer):* the codecs (gzip, zstd,
  lz4) come from `zukomp`'s static, R-free codec table in `libzukomp.a`,
  pedrobtz/zukomp#173, which keeps D5. The alternatives were `Imports:
  zukomp` with `R_GetCCallable()`, which C consumers of `libzuarchive.a`
  could not use without loading zukomp, and deferring zstd and lz4.
  zuarchive 0.1.0 is submitted only after a zukomp release on CRAN
  carries #173 and #174.
  *Decided 2026-12-03 (Stage 6):* `src/core/zuar_codec.c` calls
  `zukomp_static_api()` (zukomp.h, pedrobtz/zukomp#177, merged as
  0f7e19c) and nothing else of zukomp's: one const table, no
  registration, no R. As for the ZIP writer, `configure` looks for the
  name in the installed `libzukomp.a` and stops with the install advice
  when it is missing. The archive's vendored symbols carry zukomp's
  `zukompv_` prefix and all of it is hidden, so `zuarchive.so` still
  exports `R_init_zuarchive` alone (`tools/check-symbols.sh`).

## 11. Acceptance criteria for v0.1.0

1. Reads every ZIP, tar and CFB fixture of §7 and refuses every hostile
   one with the right class.
2. Extraction never writes outside `exdir`, proved by the traversal
   corpus.
3. Writing the same files twice gives identical bytes on all CI legs.
4. `zuxlsx` passes its suite linked against `libzuarchive.a`.
5. No `mz_` or other vendored symbol exported from `zuarchive.so`.

## 12. Open questions

- Does `zip` 3.0.2 read a member into memory? Settles how §1.2 reads.
- Should ZIP write offer zstd (method 93)? Few readers support it.
- Should `archive_open()` accept a connection, or only paths and raw?
- ~~Where does the miniz pin live?~~ Answered by D1 (2026-12-02).
- ~~How does zuarchive reach `zukomp`'s codecs with no `Imports`?~~
  Answered by D6 (2026-12-02).

## 13. Sources and verification

Checked on 2026-11-18: `tools::CRAN_package_db()` for `zip`, `archive`
and `zuarchive`; `gh repo view pedrobtz/zuarchive` (not found); the
files listed under **Source** above. Line counts are `wc -l` on those
default branches.
- *Decided 2026-12-02 (Stage 5), the tar read oracle's listed
  differences.* Go's `archive/tar` testdata (go1.25.0, 42 files) is
  checked against the headers its own `reader_test.go` expects
  (`helper-gotar.R`): name, type, size, mtime to the microsecond, link
  target, and the CRC-32 of the bytes where Go checks them; and Go's
  `TestReadTruncation` table is replayed. Where zuarchive differs:
  `pax-path-hdr.tar` and the two `sparse-formats.tar` cuts that end
  inside or after a pax header (Go: a clean end, the record dropped;
  zuarchive: `_malformed`, a record with no member is a broken archive);
  `pax-global-records.tar` (Go returns the 'g' headers as entries;
  zuarchive lists members only); `pax-nul-path.tar` (`_path`, not
  `_malformed`: a NUL in a name is a path refusal everywhere here);
  sparse files are listed with Go's expanded size but not read;
  `gnu-sparse-big.tar` and `pax-sparse-big.tar` exceed the default
  `max_total`; `writer-big.tar` and `writer-big-long.tar` (headers of a
  16 GiB member with no data; Go's writer tests) are `_malformed`.
  `pax-bad-hdr-large.tar.bz2` is not fetched (compressed; its 1 MiB
  record bound is tested with built archives at 1 MiB - 1, 1 MiB and
  1 MiB + 1). Archives written by `utils::tar()`, GNU tar 1.35 (gnu and
  pax formats) and bsdtar 3.5.3 from one tree are listed and read
  against `utils::untar()` and the tools' own listings.
- *Decided 2026-12-02 (Stage 5), tar write:* read back by
  `utils::untar()` (its internal reader), GNU tar and bsdtar (required in
  the coverage job), names of 99, 100, 101 and 255 bytes and non-ASCII;
  the headers checked field by field against POSIX's layout by an R
  reader written from the standard (`tar_layout()`); golden SHA-256.
- *Decided 2026-12-02 (Stage 5):* `tools/fuzz/tar.c`, a third job of the
  fuzz workflow (`fuzz-tar`), whose oracle is: every status from the
  set the reader may return; each name and link target well-formed UTF-8
  without NUL; header-only types size 0, a file's data inside the
  input; `find` agreeing with the duplicate rule; three chunkings
  delivering the same bytes, equal to the input's at the member's data
  offset; sparse and `"other"` members refused before a byte; the
  writer round trip (every readable file written again with
  `zuar_tarw_header()` and read back to the same names, sizes, times
  and bytes); and `max_entries` and `max_total` reopened at the found
  value and one below it.
- *Decided 2026-12-03 (Stage 6):* `fuzz-tar` reads a tar inside gzip,
  zstd or lz4, its oracle extended: an input the reader takes as
  compressed opens only if zukomp's decoder, driven in one piece by the
  harness, decodes it whole; those bytes are then the input the members
  are compared with, within `max_total` and `max_ratio`, both reopened
  at the decoded count and one decoded byte below it; the detection head
  is their first block. `fuzz` (ZIP) reads method 93 with its oracle
  unchanged. Both compile zukomp's codecs from its source
  (`src/archive/*.c`, the wrappers that build `libzukomp.a`) at the
  commit zuarchive links.
