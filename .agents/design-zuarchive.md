# RFC 0076: `zuarchive`, ZIP, tar and Compound File containers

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
- `archive_read(z, name, as = "raw")`: a raw vector, or a string when
  `as = "text"`.
- `archive_stream(z, name, callback, chunk_size)`: the byte count,
  invisibly.
- `archive_extract(x, exdir, members = NULL)`: the paths written.
- `archive_write(path, files, format, names, mtime, compression)`: the
  path.
- `archive_limits(...)`: the limits of §6.

C, through `R_RegisterCCallable` and a header in `inst/include`, and
the same functions in `inst/lib/libzuarchive.a` for consumers that, like
xlsxio, cannot take a function table: open from memory, list, find by
name, read whole, read by chunk, close; plus `cfb_stream()`.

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
- **Paths:** extraction refuses `..` components, absolute paths, drive
  letters, NUL bytes and backslashes treated as separators; symlinks
  and hard links in tar are refused unless asked for, and never point
  outside `exdir`. Duplicate names are an error on extract.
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
| C API | a fixture package linking `libzuarchive.a` gets `archive_read()`'s bytes | none |
<!-- markdownlint-enable MD013 -->

The Info-ZIP corpus is used only if its licence allows redistribution.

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
