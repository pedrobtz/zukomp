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
* miniz is linked statically from zukomp's `libzukomp.a` (`LinkingTo:
  zukomp (>= 0.2.0)`); zukomp is not loaded at run time. The ZIP writer
  needs zukomp's development version (`Remotes: pedrobtz/zukomp`), which
  `configure` checks for.
