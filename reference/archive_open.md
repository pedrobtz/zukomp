# Open an archive

`archive_open()` returns a handle over a ZIP, tar or Compound File
archive, held as a path or as a raw vector in memory. The format comes
from the bytes, never from the file name.

## Usage

``` r
archive_open(x, format = NULL, limits = archive_limits())
```

## Arguments

- x:

  A path to an archive (a single string), or a raw vector holding one.

- format:

  `NULL` to detect the format from the bytes, or one of `"zip"`, `"tar"`
  or `"cfb"` to read the archive as that format. A given format must not
  contradict the bytes; it is needed for input whose format has no magic
  number, such as a tar written before POSIX ustar.

- limits:

  The limits the readers enforce, from
  [`archive_limits()`](https://pedrobtz.github.io/zukomp/reference/archive_limits.md).

## Value

An object of class `zuarchive_handle`.

## Details

A handle over a raw vector keeps that vector alive for as long as the
handle exists, so the caller may drop its own reference. Changing the
caller's copy afterwards does not change the bytes the handle reads.

A handle over a path holds no open file between calls: each use opens
the path again, so the handle survives a change of working directory
(the path is made absolute at open) and sees the file as it is when
used. If the file has gone, using the handle raises
`zuarchive_error_not_found`; if it now holds a different format,
`zuarchive_error_format`.

A handle cannot be saved: one restored by
[`readRDS()`](https://rdrr.io/r/base/readRDS.html) or
[`unserialize()`](https://rdrr.io/r/base/serialize.html) raises
`zuarchive_error` when used. Open the archive again instead.

## Conditions

Each refusal is an error of class `zuarchive_error` and a subclass:

- `zuarchive_error_path`: `x` is neither a single path nor a raw vector,
  is `NA` or empty, or names a directory.

- `zuarchive_error_not_found`: the path does not exist or cannot be
  read.

- `zuarchive_error_format`: the bytes are of no format zuarchive reads,
  `format` is not one of the three, or `format` contradicts the bytes.

- `zuarchive_error_limit`: `limits` was not made by
  [`archive_limits()`](https://pedrobtz.github.io/zukomp/reference/archive_limits.md).

## See also

[`archive_format()`](https://pedrobtz.github.io/zukomp/reference/archive_format.md),
[`archive_limits()`](https://pedrobtz.github.io/zukomp/reference/archive_limits.md)

## Examples

``` r
# An empty ZIP archive is its end-of-central-directory record alone.
empty_zip <- as.raw(c(0x50, 0x4b, 0x05, 0x06, rep(0, 18)))
z <- archive_open(empty_zip)
z
#> <zuarchive_handle: zip, 22 bytes in memory>
archive_format(z)
#> [1] "zip"
```
