# cran-comments

## Submission

This is an update, from 0.1.0 to 0.2.0. It adds the zstd, lz4-frame and
lz4-block codecs, built from bundled Zstandard 1.5.7 and LZ4 1.10.0 sources.
`Authors@R` and `inst/COPYRIGHTS` credit their authors and copyright holders.
The bundled sources are described below.

## Test environments

* local: macOS Tahoe 26.6 (aarch64), R 4.6.2
* GitHub Actions: macOS, Windows and Ubuntu on R-release, Windows on
  R-devel, and Ubuntu on R-oldrel-1
* R-hub CRAN-like containers on R-devel: `clang23`, `ubuntu-clang` and
  `ubuntu-gcc16`

## R CMD check results

0 errors | 0 warnings | 0 notes

## Bundled third-party sources

The package bundles a trimmed copy of the miniz compression library (MIT)
under `src/vendor/miniz/`, so that it needs no system compression library and
no `SystemRequirements`.

Since 0.1.0 it also bundles Zstandard 1.5.7 (BSD-3-Clause, taken from its
BSD/GPLv2 dual licence as BSD only) under `src/vendor/zstd/` and the LZ4
library 1.10.0 (BSD-2-Clause) under `src/vendor/lz4/` (#55). Their copyright
holders -- Meta Platforms, Inc. and affiliates, Yann Collet and Tino
Reichardt -- are in `Authors@R` and `inst/COPYRIGHTS`; `LICENSE.note`
summarises all three licences, and each licence is installed under
`licenses/`. Each library carries a local patch which removes a
`#pragma ... diagnostic ignored` and changes no code. zstd carries three more,
which make its streaming decoder agree with its one-shot decoder: it checks
a frame's declared content size when the frame ends in an empty last block,
measures an RLE block's size as RFC 8878 defines it, and refuses a
compressed block of size 0. Neither library's public
functions are exported from the shared object, which still exports
`R_init_zukomp` only.

* Source tarball: 860 KB (223 KB for 0.1.0), measured 2026-11-23 with
  `R CMD build` on this version.
* Installed size: 1.3 MB on macOS (aarch64).
* Install time from the tarball: 27 s on macOS (x86_64, clang `-O2`).

* Authors and copyright holders are listed in `Authors@R` and
  `inst/COPYRIGHTS`. The
  upstream licence is in `src/vendor/miniz/LICENSE`.
* Seven small local patches are applied, each recorded in `inst/COPYRIGHTS`.
  They add a compile-out guard for the PNG writer, make the decoder reject
  out-of-range match distances (with a history count that saturates, so it
  cannot wrap on 32-bit platforms), blocks with no end-of-block code, and the
  literal/length and distance codes RFC 1951 reserves, make miniz's
  `assert()` macro overridable so it cannot abort R, and make the ZIP reader
  in the static library refuse four hostile archives it accepted or hung on
  (#92). The seventh keeps the ZIP writer, which only the static library
  contains (#174), from reading the clock or the time zone.

## Installed files beyond the shared object

For packages that link to zukomp through `LinkingTo`, `src/install.libs.R`
also installs:

* `lib/libzukomp.a` (under `R_ARCH`): a second, position-independent build of
  the bundled miniz with its ZIP reader and writer enabled. R never loads it.
* `include/miniz.h`, the matching header.
* `licenses/miniz-LICENSE`, miniz's MIT notice, since `miniz.h` carries none.

The source tarball contains no object code.

## Reverse dependencies

None on CRAN.
