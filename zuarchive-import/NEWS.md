# zuarchive 0.0.0.9000 (development version)

* Initial CRAN submission.
* `archive_open()` opens a ZIP, tar or Compound File archive from a path or
  a raw vector and returns a handle; `archive_format()` names the format
  from the bytes' magic numbers; `archive_limits()` sets the limits the
  readers will enforce. Refusals are conditions of class `zuarchive_error`
  with the subclasses `zuarchive_error_format`, `_path`, `_not_found` and
  `_limit`.
* miniz is linked statically from zukomp's `libzukomp.a` (`LinkingTo:
  zukomp (>= 0.2.0)`); zukomp is not loaded at run time.
