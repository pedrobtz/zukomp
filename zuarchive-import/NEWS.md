# zuarchive 0.0.0.9000 (development version)

* Initial CRAN submission.
* `archive_open()` opens a ZIP, tar or Compound File archive from a path or
  a raw vector and returns a handle; `archive_format()` names the format
  from the bytes' magic numbers; `archive_limits()` sets the limits the
  readers will enforce. Refusals are conditions of class `zuarchive_error`
  with the subclasses `zuarchive_error_format`, `_path`, `_not_found` and
  `_limit`.
* `archive_list()` lists a ZIP's members (name, sizes, method,
  modification time, type, encryption); `archive_read()` returns one
  member as a raw vector or as UTF-8 text; `archive_stream()` hands a
  member to a callback in chunks. Stored and DEFLATE members are read,
  ZIP64 included, with every CRC-32 checked and every `archive_limits()`
  limit enforced before anything is inflated. Encrypted members raise
  `zuarchive_error_encrypted`, other compression methods
  `zuarchive_error_format`, corrupt archives `zuarchive_error_malformed`
  and a CRC mismatch `zuarchive_error_crc`.
* `archive_write()` writes a ZIP from files: stored or DEFLATE, entries in
  the order given, ZIP64 when sizes or counts need it, UTF-8 names. With
  the default `mtime = "fixed"` the same inputs give the same bytes on
  every platform, locale and time zone; no host-dependent field is
  written. A failed write leaves `path` as it was.
* `archive_extract()` writes a ZIP's members under `exdir`, and never
  outside it: every member's path is checked before anything is written,
  and `..`, absolute paths, drive letters, colons, backslashes, NUL bytes,
  duplicate paths and symbolic links are refused with
  `zuarchive_error_path` (on Windows, device names and trailing dots or
  spaces too). Nothing is overwritten, and a symbolic link on the way is
  not followed. A member found corrupt part-way is removed, and the
  condition lists in `written` the files written before it.
* `archive_list()`, `archive_read()` and `archive_stream()` read Compound
  Files ([MS-CFB], "OLE2": legacy `.doc`, `.xls`, `.ppt`, encrypted Office
  files), versions 3 and 4. Storages and streams are listed by path from
  the root entry (`"Root Entry/WordDocument"`), storages as directories;
  a stream reads by that path, matched byte for byte. Every sector chain
  is checked before any byte is handed over, and every `archive_limits()`
  limit but `max_ratio` applies. Loops, sectors past the end, two names
  equal but for case and other corruption raise
  `zuarchive_error_malformed`; a name with a NUL or `/`
  `zuarchive_error_path`. `archive_extract()` refuses Compound Files with
  `zuarchive_error_format` for now.
* tar archives are read and written. `archive_list()`, `archive_read()`,
  `archive_stream()` and `archive_extract()` take ustar, pax (extended
  and global headers), GNU (long names, base-256 numbers), star and V7
  archives, every header checked as Go's `archive/tar` checks it before
  anything is read; `archive_list()`'s `type` gains `"hardlink"` and
  `"other"`, and pax times keep their fraction of a second. GNU sparse
  files are listed but not read, and devices and FIFOs are not read or
  extracted (`zuarchive_error_format`).
  `archive_write(format = "tar")` writes POSIX ustar, with a pax header
  for a name over 100 bytes or not ASCII, reproducible to the byte.
* A tar compressed with gzip, zstd or lz4 (`.tar.gz`, `.tgz`, `.tar.zst`,
  `.tar.lz4`) is read by `archive_list()`, `archive_read()`,
  `archive_stream()` and `archive_extract()` as the plain tar would be,
  the compression found from the bytes; `archive_format()` says `"tar"`.
  The whole stream is decoded and checked before anything is read, in
  constant memory: a stream that is corrupt, cut short or followed by
  other bytes raises `zuarchive_error_malformed`, one whose checksum
  fails `zuarchive_error_crc`. Concatenated gzip members and zstd or lz4
  frames read as one stream. `max_total` also bounds the bytes the
  stream decodes to and `max_ratio` those over the file's. bzip2, xz and
  compress stay `zuarchive_error_format`.
* ZIP members compressed with Zstandard (method 93) are read.
* `archive_extract()` gains `links = FALSE`. By default every symbolic
  or hard link member, ZIP or tar, is refused with `zuarchive_error_path`.
  With `links = TRUE` a symbolic link is written when its target stays
  inside `exdir`, and a hard link is written as a copy of an earlier
  member it names; targets that are absolute or climb out are refused
  either way. On Windows a symbolic link the process may not create is
  `zuarchive_error_path`, naming the missing privilege.
* `archive_write()`'s `compression` now defaults to `NULL`, each
  format's own: DEFLATE for ZIP, none for tar. `compression = "deflate"`
  with `format = "tar"` is `zuarchive_error_format`.
* A C interface for other packages (`inst/include/zuarchive.h`): open a
  ZIP, tar or Compound File from memory or a path, list, find a member by
  name, read it whole or stream it in chunks, read a Compound File stream
  by its path below the root (`zuar_archive_cfb_stream()`), with the same
  limits, checks and statuses as the R readers. Link the installed
  `lib${R_ARCH}/libzuarchive.a` and then zukomp's `libzukomp.a` with
  `LinkingTo: zuarchive` and no `Imports`, or reach the same functions
  through `zuarchive_api()` (`zuarchive-r.h`) with `Imports: zuarchive`.
* The C interface also reads a member by pulling: `zuar_archive_member_open()`,
  then `zuar_member_read()` for as many bytes as the caller wants at a
  time, then `zuar_member_close()`. The bytes are `zuar_archive_read()`'s,
  in any piece size; a ZIP member's CRC-32 is compared after its last byte
  has been handed over. Several members may be open at once, and closing
  the archive first leaves them safe to close. This is how a parser that
  suspends between pieces, such as zuxlsx's, reads a worksheet.
* Paths are UTF-8 for the C interface on every system, and on Windows
  zuarchive opens, creates and extracts through the wide-character
  functions, so a path outside the system code page works under R 4.1 too.
  `zuar_archive_open_path()` refuses a path that is not valid UTF-8 with
  `ZUAR_E_ARG`.
* miniz is linked statically from zukomp's `libzukomp.a` (`LinkingTo:
  zukomp (>= 0.2.0)`); zukomp is not loaded at run time. The ZIP writer
  and the gzip, zstd and lz4 codecs (`zukomp_static_api()`) need zukomp's
  development version (`Remotes: pedrobtz/zukomp`), which `configure`
  checks for.
