#' List the members of an archive
#'
#' `archive_list()` returns one row per member of the archive, in the order
#' of the archive's central directory, duplicates included.
#'
#' Before listing, the whole central directory is checked against the
#' handle's [archive_limits()]: more members than `max_entries`, a name
#' longer than `max_name` bytes, or declared sizes adding up to more than
#' `max_total` refuse the archive, as do members that lie outside the bytes
#' before the central directory or overlap one another. Nothing is inflated.
#'
#' **Names** are returned in UTF-8. A name that is well-formed UTF-8 is read
#' as UTF-8, whether or not the archive sets the UTF-8 flag; any other name
#' is read as IBM code page 437, the encoding the ZIP specification gives
#' names without the flag.
#'
#' **Times.** A ZIP member's MS-DOS date and time carry no time zone. They
#' are read as UTC, so `mtime` is the same in every session whatever its
#' time zone, and shows the clock time the writer stored when printed in
#' UTC. When the member carries one of the extra fields that record a time
#' in UTC (extended timestamp 0x5455, NTFS 0x000a, or the Unix fields 0x000d
#' and 0x5855), `mtime` comes from it instead: the last such field wins, as
#' in Go's `archive/zip`.
#'
#' @param z A handle from [archive_open()].
#'
#' @return A data frame with one row per member and the columns:
#'
#' * `name`: the member name, in UTF-8.
#' * `size`: the uncompressed size in bytes, as the archive declares it.
#' * `compressed`: the compressed size in bytes.
#' * `method`: the compression method: `"stored"`, `"deflate"`, or the name
#'   of one zuarchive cannot read (`"deflate64"`, `"bzip2"`, `"lzma"`,
#'   `"zstd"`, `"xz"`, `"ppmd"`, `"aes"`), or `"method <n>"` for any other.
#' * `mtime`: the modification time, a `POSIXct` in UTC.
#' * `type`: `"file"`, `"directory"` or `"symlink"`.
#' * `encrypted`: `TRUE` for a member encrypted with ZipCrypto, strong
#'   encryption or WinZip AES.
#'
#' @section Conditions:
#' Every refusal is an error of class `zuarchive_error` and a subclass:
#'
#' * `zuarchive_error_limit`: a limit is exceeded; the condition's `limit`
#'   field names it.
#' * `zuarchive_error_malformed`: the central directory is missing,
#'   truncated or inconsistent, or members overlap or point outside the
#'   archive.
#' * `zuarchive_error_encrypted`: the central directory itself is encrypted.
#' * `zuarchive_error_format`: a feature zuarchive does not read, such as a
#'   multi-disk archive; or a handle over a tar or Compound File archive,
#'   which this version cannot list yet.
#' * `zuarchive_error_path`: a member name contains a NUL byte.
#' * `zuarchive_error_not_found`: the handle's file has gone.
#'
#' `z` that is not a handle, or a handle that is not open, raises
#' `zuarchive_error`.
#'
#' @seealso [archive_read()], [archive_stream()], [archive_open()]
#' @export
#' @examples
#' z <- archive_open(system.file("extdata", "hello.zip", package = "zuarchive"))
#' archive_list(z)
archive_list <- function(z) {
  call <- sys.call()
  zip_handle(z, call = call)
  res <- .Call(C_zuarchive_zip_list, z)
  if (res[[1L]] != zuarchive_code("ZUAR_OK")) {
    abort_status(res[[1L]], path = handle_path(z), call = call)
  }
  cols <- res[[2L]]
  data.frame(
    name = cols$name,
    size = cols$size,
    compressed = cols$compressed,
    method = method_name(cols$method),
    mtime = .POSIXct(cols$mtime, tz = "UTC"),
    type = type_name(cols$type),
    encrypted = cols$encrypted,
    stringsAsFactors = FALSE
  )
}

#' Read one member of an archive
#'
#' `archive_read()` returns the bytes of one member, inflated and checked
#' against the member's CRC-32, as a raw vector or as a string.
#'
#' The member is found by its exact name, as [archive_list()] shows it.
#' Before anything is inflated, the member is checked against the handle's
#' [archive_limits()] (`max_member`, `max_ratio`, and the archive-wide
#' limits [archive_list()] checks); while it is inflated, it may not grow
#' past the size the archive declares. A member that fails any check returns
#' nothing: the whole member is read and checked before a value is
#' returned.
#'
#' A name that more than one member carries is refused: ZIP readers
#' disagree on which of them it means, so zuarchive reads none.
#'
#' @param z A handle from [archive_open()].
#' @param name The member's name: a single string, compared with the
#'   members' names after conversion to UTF-8.
#' @param as `"raw"` for a raw vector, or `"text"` for a single string
#'   marked as UTF-8. Text must be well-formed UTF-8 without NUL bytes; it is
#'   returned byte for byte, a byte order mark included.
#'
#' @return A raw vector, or for `as = "text"` a character string of length
#'   one.
#'
#' @section Conditions:
#' Every refusal is an error of class `zuarchive_error` and a subclass. Those
#' of [archive_list()], and:
#'
#' * `zuarchive_error_not_found`: no member has that name.
#' * `zuarchive_error_crc`: the member's bytes do not match its CRC-32.
#' * `zuarchive_error_malformed`: the member's data is corrupt, ends early,
#'   does not decode to the declared size, or lies outside its bounds; or
#'   more than one member has that name.
#' * `zuarchive_error_encrypted`: the member is encrypted.
#' * `zuarchive_error_format`: the member is compressed with a method other
#'   than stored or DEFLATE (zstd among them), or, for `as = "text"`, is not
#'   UTF-8 text; or `as` is neither `"raw"` nor `"text"`.
#' * `zuarchive_error_limit`: `max_member` or `max_ratio` is exceeded.
#' * `zuarchive_error_path`: `name` is not a single non-empty string.
#'
#' The condition carries `member`, the name asked for.
#'
#' @seealso [archive_stream()] to read a large member in pieces,
#'   [archive_list()]
#' @export
#' @examples
#' z <- archive_open(system.file("extdata", "hello.zip", package = "zuarchive"))
#' archive_read(z, "hello.txt")
#' archive_read(z, "hello.txt", as = "text")
archive_read <- function(z, name, as = "raw") {
  call <- sys.call()
  zip_handle(z, call = call)
  key <- member_key(name, call = call)
  if (
    !is.character(as) ||
      length(as) != 1L ||
      is.na(as) ||
      !as %in% c("raw", "text")
  ) {
    zuarchive_abort("format", "`as` must be \"raw\" or \"text\".", call = call)
  }
  res <- .Call(C_zuarchive_zip_read, z, key)
  if (res[[1L]] != zuarchive_code("ZUAR_OK")) {
    abort_status(res[[1L]], path = handle_path(z), call = call, member = name)
  }
  bytes <- res[[2L]]
  if (identical(as, "raw")) {
    return(bytes)
  }
  as_text(bytes, name, path = handle_path(z), call = call)
}

#' Read one member of an archive in chunks
#'
#' `archive_stream()` inflates one member and calls `callback` with each
#' chunk of its bytes, in order, so a member larger than memory can be
#' processed. The member is found and checked as [archive_read()] does.
#'
#' Chunks are handed over as they are inflated, so the CRC-32 can only be
#' compared after the last one: when it does not match, `callback` has
#' already seen every byte of the member, and the error's `delivered` field
#' says how many. A member that is corrupt part-way stops at the first
#' corrupt byte, and `delivered` counts the bytes handed over until then;
#' it never exceeds the size the archive declares. Every chunk but the last
#' of a complete member has exactly `chunk_size` bytes, so the bytes inflated
#' after the last whole chunk and before the corrupt byte are not handed
#' over.
#'
#' An error raised by `callback` stops the stream and is passed on as it
#' is; the archive is closed on the way out, so the handle can be read
#' again at once.
#'
#' @inheritParams archive_read
#' @param callback A function called as `callback(chunk)` for each chunk,
#'   `chunk` being a raw vector. Its value is ignored.
#' @param chunk_size The size of each chunk in bytes, the last excepted. A
#'   whole number from 1 to `.Machine$integer.max`.
#'
#' @return The number of bytes handed to `callback`, invisibly.
#'
#' @section Conditions:
#' Those of [archive_read()], each with `delivered`, the number of bytes
#' `callback` received before the failure, and:
#'
#' * `zuarchive_error_limit`: `chunk_size` is not a whole number from 1 to
#'   `.Machine$integer.max`.
#' * `zuarchive_error`: `callback` is not a function.
#'
#' @seealso [archive_read()]
#' @export
#' @examples
#' z <- archive_open(system.file("extdata", "hello.zip", package = "zuarchive"))
#' archive_stream(z, "hello.txt", function(chunk) print(rawToChar(chunk)),
#'   chunk_size = 2)
archive_stream <- function(z, name, callback, chunk_size = 65536) {
  call <- sys.call()
  zip_handle(z, call = call)
  key <- member_key(name, call = call)
  if (!is.function(callback)) {
    zuarchive_abort(NULL, "`callback` must be a function.", call = call)
  }
  chunk <- check_limit(
    chunk_size,
    "chunk_size",
    .Machine$integer.max,
    call = call
  )
  res <- .Call(C_zuarchive_zip_stream, z, key, callback, chunk, environment())
  if (res[[1L]] != zuarchive_code("ZUAR_OK")) {
    abort_status(
      res[[1L]],
      path = handle_path(z),
      call = call,
      member = name,
      delivered = res[[3L]]
    )
  }
  invisible(res[[3L]])
}

# The reader's entry check: z is a live handle over bytes that still detect
# as at open, and the format is one this version reads.
zip_handle <- function(z, call = sys.call(-1L)) {
  if (!inherits(z, "zuarchive_handle")) {
    zuarchive_abort(
      NULL,
      "`z` must be a handle from archive_open().",
      call = call
    )
  }
  fmt <- format_name(handle_check(z, call = call))
  if (!identical(fmt, "zip")) {
    zuarchive_abort(
      "format",
      sprintf(
        "Reading %s archives is not supported yet: this version reads ZIP.",
        if (identical(fmt, "cfb")) "Compound File" else fmt
      ),
      path = handle_path(z),
      call = call
    )
  }
  invisible(z)
}

handle_path <- function(z) {
  info <- handle_info(z)
  if (is.null(info)) NA_character_ else info$path
}

# A member name as the UTF-8 bytes C compares with the members' names.
member_key <- function(name, call = sys.call(-1L)) {
  if (
    !is.character(name) || length(name) != 1L || is.na(name) || !nzchar(name)
  ) {
    zuarchive_abort(
      "path",
      "`name` must be a single non-empty string: a member name.",
      call = call
    )
  }
  charToRaw(enc2utf8(name))
}

as_text <- function(bytes, name, path, call) {
  if (any(bytes == as.raw(0L))) {
    zuarchive_abort(
      "format",
      sprintf(
        "Member %s holds a NUL byte, so it is not text; read it with as = \"raw\".",
        encodeString(name, quote = "\"")
      ),
      path = path,
      member = name,
      call = call
    )
  }
  text <- rawToChar(bytes)
  if (!validUTF8(text)) {
    zuarchive_abort(
      "format",
      sprintf(
        "Member %s is not UTF-8 text; read it with as = \"raw\".",
        encodeString(name, quote = "\"")
      ),
      path = path,
      member = name,
      call = call
    )
  }
  Encoding(text) <- "UTF-8"
  text
}

# APPNOTE.TXT 4.4.5: the compression methods by number.
method_names <- c(
  "0" = "stored",
  "8" = "deflate",
  "9" = "deflate64",
  "12" = "bzip2",
  "14" = "lzma",
  "93" = "zstd",
  "95" = "xz",
  "98" = "ppmd",
  "99" = "aes"
)

method_name <- function(code) {
  out <- unname(method_names[as.character(code)])
  unknown <- is.na(out)
  out[unknown] <- paste("method", code[unknown])
  out
}

type_name <- function(code) {
  codes <- zuarchive_codes()
  c("file", "directory", "symlink")[match(
    code,
    codes[c("ZUAR_TYPE_FILE", "ZUAR_TYPE_DIR", "ZUAR_TYPE_SYMLINK")]
  )]
}
