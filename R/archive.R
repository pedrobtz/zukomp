#' Open an archive
#'
#' `archive_open()` returns a handle over a ZIP, tar or Compound File
#' archive, held as a path or as a raw vector in memory. The format comes
#' from the bytes, never from the file name.
#'
#' A handle over a raw vector keeps that vector alive for as long as the
#' handle exists, so the caller may drop its own reference. Changing the
#' caller's copy afterwards does not change the bytes the handle reads.
#'
#' A handle over a path holds no open file between calls: each use opens the
#' path again, so the handle survives a change of working directory (the path
#' is made absolute at open) and sees the file as it is when used. If the
#' file has gone, using the handle raises `zuarchive_error_not_found`; if it
#' now holds a different format, `zuarchive_error_format`.
#'
#' A handle cannot be saved: one restored by [readRDS()] or [unserialize()]
#' raises `zuarchive_error` when used. Open the archive again instead.
#'
#' @param x A path to an archive (a single string), or a raw vector holding
#'   one.
#' @param format `NULL` to detect the format from the bytes, or one of
#'   `"zip"`, `"tar"` or `"cfb"` to read the archive as that format. A given
#'   format must not contradict the bytes; it is needed for input whose
#'   format has no magic number, such as a tar written before POSIX ustar.
#' @param limits The limits the readers enforce, from [archive_limits()].
#'
#' @return An object of class `zuarchive_handle`.
#'
#' @section Conditions:
#' Each refusal is an error of class `zuarchive_error` and a subclass:
#'
#' * `zuarchive_error_path`: `x` is neither a single path nor a raw vector,
#'   is `NA` or empty, or names a directory.
#' * `zuarchive_error_not_found`: the path does not exist or cannot be read.
#' * `zuarchive_error_format`: the bytes are of no format zuarchive reads,
#'   `format` is not one of the three, or `format` contradicts the bytes.
#' * `zuarchive_error_limit`: `limits` was not made by [archive_limits()].
#'
#' @seealso [archive_format()], [archive_limits()]
#' @export
#' @examples
#' # An empty ZIP archive is its end-of-central-directory record alone.
#' empty_zip <- as.raw(c(0x50, 0x4b, 0x05, 0x06, rep(0, 18)))
#' z <- archive_open(empty_zip)
#' z
#' archive_format(z)
archive_open <- function(x, format = NULL, limits = archive_limits()) {
  open_handle(x, format, limits, call = sys.call())
}

# archive_open()'s work, for the functions that take a path or bytes as
# well as a handle (archive_extract()), so their refusals name their own
# call.
open_handle <- function(x, format = NULL, limits = archive_limits(),
                        call = sys.call(-1L)) {
  wanted <- check_format_arg(format, call = call)
  lims <- limits_vector(limits, call = call)
  src <- archive_source(x, call = call)
  sniffed <- detect_source(src, call = call)

  if (is.na(sniffed) && is.na(wanted)) {
    zuarchive_abort(
      "format",
      paste0(
        "Cannot tell the archive format from the bytes: they start with no ",
        "ZIP, tar or Compound File magic number. Give `format` if the ",
        "archive is one of those."
      ),
      path = src$path, call = call
    )
  }
  if (!is.na(sniffed) && !is.na(wanted) && sniffed != wanted) {
    zuarchive_abort(
      "format",
      sprintf(
        "`format` is \"%s\", but the bytes are a %s archive.",
        wanted, sniffed
      ),
      path = src$path, call = call
    )
  }
  fmt <- if (is.na(wanted)) sniffed else wanted
  sniffed_code <- if (is.na(sniffed)) {
    zuarchive_code("ZUAR_FORMAT_NONE")
  } else {
    format_code(sniffed)
  }
  h <- .Call(
    C_zuarchive_open,
    if (is.na(src$path)) src$raw else src$path,
    format_code(fmt), sniffed_code, lims
  )
  if (!inherits(h, "zuarchive_handle")) {
    abort_status(h, path = src$path, call = call)
  }
  h
}

#' Detect the format of an archive
#'
#' `archive_format()` names the container format the bytes start with, from
#' the magic numbers the format specifications define. It reads at most the
#' first 512 bytes of a file.
#'
#' The magic numbers are, at the offsets the specifications give:
#'
#' * ZIP ([APPNOTE.TXT](https://pkware.cachefly.net/webdocs/casestudies/APPNOTE.TXT)
#'   4.3.7 and 4.3.16): a local file header, `PK\3\4`, or, for an archive
#'   with no members, the end of central directory record, `PK\5\6`, at
#'   offset 0.
#' * tar (POSIX ustar): `ustar\0` at offset 257, or GNU tar's `ustar  \0`.
#' * Compound File (MS-CFB, section 2.2): `D0 CF 11 E0 A1 B1 1A E1` at offset 0.
#'
#' ZIP and Compound File are tried first, because a tar archive starts with
#' a member name, which may be any bytes. A ZIP archive with data before its
#' first member, such as a self-extracting one, and a tar archive older than
#' POSIX ustar are not detected; [archive_open()] opens them when given
#' `format`.
#'
#' Bytes with none of those magic numbers that start with gzip's (`1F 8B`,
#' RFC 1952), zstd's (`28 B5 2F FD`, RFC 8878) or an LZ4 frame's
#' (`04 22 4D 18`) are decoded until they yield 512 bytes, and those are
#' looked at for tar's magic number: a `.tar.gz`, `.tar.zst` or `.tar.lz4`
#' is `"tar"`. Nothing else is read inside a compression, so a gzip of a
#' ZIP archive is `NA`.
#'
#' @param x A path to a file (a single string), a raw vector, or a handle
#'   from [archive_open()].
#'
#' @return `"zip"`, `"tar"`, `"cfb"`, or `NA` when the bytes start with none
#'   of those magic numbers. For a handle, the format it reads the archive as.
#'
#' @section Conditions:
#' `zuarchive_error_path` when `x` is none of the three, is `NA` or empty, or
#' names a directory; `zuarchive_error_not_found` when the path does not
#' exist or cannot be read. A handle that is not open raises
#' `zuarchive_error`; one whose file has changed format since it was opened
#' raises `zuarchive_error_format`.
#'
#' @seealso [archive_open()]
#' @export
#' @examples
#' archive_format(as.raw(c(0x50, 0x4b, 0x03, 0x04)))   # ZIP local header
#' archive_format(as.raw(c(0xd0, 0xcf, 0x11, 0xe0, 0xa1, 0xb1, 0x1a, 0xe1)))
#' archive_format(charToRaw("plain text"))
archive_format <- function(x) {
  call <- sys.call()
  if (inherits(x, "zuarchive_handle")) {
    return(format_name(handle_check(x, call = call)))
  }
  detect_source(archive_source(x, call = call), call = call)
}

#' @export
print.zuarchive_handle <- function(x, ...) {
  info <- handle_info(x)
  if (is.null(info)) {
    cat("<zuarchive_handle: not open>\n")
  } else {
    where <- if (identical(info$source, "path")) {
      info$path
    } else {
      sprintf("%.0f bytes in memory", info$size)
    }
    cat(sprintf("<zuarchive_handle: %s, %s>\n", format_name(info$format), where))
  }
  invisible(x)
}

# The input as list(raw, path): a raw vector, or one existing file's
# absolute path in the native encoding (path NA for raw input).
archive_source <- function(x, call = sys.call(-1L)) {
  if (is.raw(x)) {
    return(list(raw = x, path = NA_character_))
  }
  if (!is.character(x) || length(x) != 1L || is.na(x) || !nzchar(x)) {
    zuarchive_abort(
      "path",
      "`x` must be a path (a single non-empty string) or a raw vector.",
      path = NA_character_, call = call
    )
  }
  # Not enc2native(): on Windows under R 4.1 a name outside the code page
  # would not survive it. The C glue hands the core UTF-8 there, the
  # native encoding elsewhere (design section 5, 2026-12-03).
  path <- normalizePath(path.expand(x), mustWork = FALSE)
  if (dir.exists(path)) {
    zuarchive_abort(
      "path",
      sprintf("`x` names a directory, not a file: %s.", encodeString(x, quote = "\"")),
      path = path, call = call
    )
  }
  if (!file.exists(path)) {
    zuarchive_abort(
      "not_found",
      sprintf("No file at %s.", encodeString(x, quote = "\"")),
      path = path, call = call
    )
  }
  list(raw = NULL, path = path)
}

# The format name the source's bytes start with, or NA.
detect_source <- function(src, call = sys.call(-1L)) {
  res <- .Call(C_zuarchive_detect, if (is.na(src$path)) src$raw else src$path)
  if (res[[1L]] != zuarchive_code("ZUAR_OK")) {
    abort_status(res[[1L]], path = src$path, call = call)
  }
  format_name(res[[2L]])
}

check_format_arg <- function(format, call = sys.call(-1L)) {
  if (is.null(format)) {
    return(NA_character_)
  }
  if (!is.character(format) || length(format) != 1L || is.na(format) ||
    !format %in% c("zip", "tar", "cfb")) {
    zuarchive_abort(
      "format",
      "`format` must be NULL, \"zip\", \"tar\" or \"cfb\".",
      call = call
    )
  }
  format
}

# The entry check every reader makes before it touches a handle's bytes:
# the handle is live, and its bytes still detect as they did at open.
# Returns the core's format code; raises the classed condition otherwise.
handle_check <- function(z, call = sys.call(-1L)) {
  res <- .Call(C_zuarchive_handle_check, z)
  if (res[[1L]] != zuarchive_code("ZUAR_OK")) {
    info <- handle_info(z)
    abort_status(
      res[[1L]],
      path = if (is.null(info)) NA_character_ else info$path,
      call = call
    )
  }
  res[[2L]]
}

# What C holds for a handle: list(source, format, path, size, limits), or
# NULL when the handle is not live.
handle_info <- function(z) {
  .Call(C_zuarchive_handle_info, z)
}

# Runs the handle's finalizer now; TRUE when it freed a live handle.
handle_release <- function(z) {
  .Call(C_zuarchive_handle_release, z)
}

# c(linked, header): miniz's version from the libzukomp.a linked in, and
# from the miniz.h compiled against.
miniz_version <- function() {
  .Call(C_zuarchive_miniz_version)
}
