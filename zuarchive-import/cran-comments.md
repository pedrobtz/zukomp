## R CMD check results

0 errors | 0 warnings | 1 note

* This is a new submission.

## Test environments

`R CMD check --as-cran` on GitHub Actions, through the shared
[pedrobtz/r-actions](https://github.com/pedrobtz/r-actions) workflows:

* macOS (aarch64-apple-darwin23), R 4.6.2
* Windows (x86_64-w64-mingw32, ucrt), R 4.6.2
* Windows (x86_64-w64-mingw32, ucrt), R-devel
* Ubuntu (x86_64-pc-linux-gnu), R 4.6.2
* Ubuntu (x86_64-pc-linux-gnu), R 4.5.3 (oldrel-1)
* R-devel in the R-hub containers: `ubuntu-gcc16`, `ubuntu-clang`,
  `clang23`, `nold` (R built without long doubles) and `nosuggests`
  (no suggested package installed)

Also run in the same CI: AddressSanitizer and UndefinedBehaviorSanitizer
(gcc and clang), valgrind, LTO, rchk, gcc's `-fanalyzer`, `rcnst`,
`rlibro`, and the HTML validator over the rendered help pages.

## Compiled code

The package links miniz and the gzip, zstd and lz4 codecs statically from
zukomp's `libzukomp.a` (`LinkingTo: zukomp`); zukomp is not loaded at run
time and is not in `Imports`. The package installs its own static library,
`lib${R_ARCH}/libzuarchive.a`, for packages that link its C interface.

## Method References

There are no published references describing the methods in this
package. It implements published file formats: PKWARE's ZIP
specification (APPNOTE.TXT), POSIX ustar and pax, and Microsoft's
Compound File Binary format ([MS-CFB]), which the help pages cite where
they apply.
