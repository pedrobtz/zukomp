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
* miniz is linked statically from zukomp's `libzukomp.a` (`LinkingTo:
  zukomp (>= 0.2.0)`); zukomp is not loaded at run time.
