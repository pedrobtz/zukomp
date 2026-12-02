#' Write an archive
#'
#' `archive_write()` writes files into a new ZIP archive, one member per
#' file, in the order given. The same files, names, times and compression
#' give the same bytes on every platform: the archive holds nothing about
#' the machine that wrote it.
#'
#' **Reproducible.** Members are written in the order of `files`, with the
#' names given and no extra fields (no owner, permissions or host times),
#' compressed at a fixed DEFLATE level, and dated by `mtime` alone. With
#' `mtime = "fixed"` (the default) every member is dated 1980-01-01 00:00:00,
#' the first time a ZIP member can carry, so writing the same files twice,
#' anywhere, gives identical archives.
#'
#' **Times.** A ZIP member's time is the MS-DOS date and time, which has no
#' time zone and a resolution of two seconds. zuarchive stores the UTC
#' date and time of `mtime`, rounded down to an even second, and reads it
#' back as UTC, so [archive_list()] returns it unchanged in any time zone.
#' To date members as the files are, pass `mtime = file.mtime(files)`.
#'
#' **ZIP64.** The archive uses the ZIP64 records when it needs them, decided
#' from the inputs before anything is written: when it has 65535 members or
#' more, a member of 4 GiB (2^32 - 1 bytes) or more, or members that could
#' add up to that much. Otherwise it is a plain ZIP that any reader opens.
#'
#' **Names** must be relative paths that [archive_extract()] would accept,
#' written in their plain form: no `..` component, no leading `/`, no
#' backslash, colon or NUL, no empty or `.` component, no trailing `/`. They
#' are stored in UTF-8, with the archive's UTF-8 flag set. A name can be used
#' once.
#'
#' The archive is written to a temporary file beside `path` and renamed into
#' place when it is complete, so a failure leaves no partial archive and
#' does not touch an existing file at `path`.
#'
#' @param path Where to write the archive: a single path. An existing file
#'   there is replaced.
#' @param files The files to archive: a character vector of paths. Each must
#'   be a regular file; a directory is refused. May be empty, which writes
#'   an archive with no members.
#' @param format `"zip"`. (`"tar"` comes in a later version.)
#' @param names The member names, one per file: a character vector as long
#'   as `files`. By default, the files' base names.
#' @param mtime `"fixed"`, or the members' modification times: a `POSIXct`
#'   of length one (for every member) or as long as `files`, from
#'   1980-01-01 00:00:00 to 2107-12-31 23:59:58 UTC.
#' @param compression `"deflate"` or `"stored"`. Members of three bytes or
#'   fewer are always stored, as DEFLATE cannot shrink them.
#'
#' @return `path`, invisibly.
#'
#' @section Conditions:
#' Each refusal is an error of class `zuarchive_error` and a subclass:
#'
#' * `zuarchive_error_path`: `path` is not a single path or names a
#'   directory; `files` is not a character vector without `NA` or empty
#'   strings, or names a directory; `names` is not a character vector as
#'   long as `files`, or holds a name that is `NA`, empty, longer than 65535
#'   bytes, not a safe relative path in its plain form, or repeated.
#' * `zuarchive_error_not_found`: a file in `files` does not exist or cannot
#'   be read, or the directory `path` would go in does not exist.
#' * `zuarchive_error_format`: `format`, `mtime` or `compression` is not
#'   one of the values above; or a member cannot be represented in a ZIP
#'   archive as miniz writes one (a DEFLATE member of 4 GiB or more whose
#'   compressed bytes would start past the first 4 GiB of the archive, or
#'   incompressible data within a few hundred kilobytes under 4 GiB).
#'
#' A failure to write the archive itself (a full disk) raises
#' `zuarchive_error` with no subclass. Conditions about one member carry
#' `member`, its name, and `path`, its file.
#'
#' @seealso [archive_extract()], [archive_list()]
#' @export
#' @examples
#' src <- tempfile()
#' dir.create(src)
#' writeLines("Hello, archive.", file.path(src, "hello.txt"))
#' writeLines(c("x,y", "1,2"), file.path(src, "data.csv"))
#'
#' out <- tempfile(fileext = ".zip")
#' archive_write(out, file.path(src, c("hello.txt", "data.csv")))
#' archive_list(archive_open(out))
#'
#' # Dated as the files are, in a directory of the archive:
#' archive_write(out, file.path(src, c("hello.txt", "data.csv")),
#'   names = c("docs/hello.txt", "docs/data.csv"),
#'   mtime = file.mtime(file.path(src, c("hello.txt", "data.csv"))))
#' archive_list(archive_open(out))
archive_write <- function(
  path,
  files,
  format = "zip",
  names = basename(files),
  mtime = "fixed",
  compression = "deflate"
) {
  call <- sys.call()
  out <- write_destination(path, call = call)
  write_format(format, call = call)
  files <- write_sources(files, call = call)
  key <- write_names(names, length(files), call = call)
  times <- write_times(mtime, length(files), call = call)
  deflate <- write_compression(compression, call = call)

  sizes <- file.size(files)
  unreadable <- which(is.na(sizes))
  if (length(unreadable) > 0L) {
    i <- unreadable[[1L]]
    zuarchive_abort(
      "not_found",
      sprintf("Cannot read %s.", shown(files[[i]])),
      path = files[[i]],
      member = names[[i]],
      call = call
    )
  }

  tmp <- tempfile(".zuarchive-", tmpdir = dirname(out), fileext = ".tmp")
  on.exit(unlink(tmp), add = TRUE)
  res <- .Call(C_zuarchive_zip_write, tmp, key, files, sizes, times, deflate)
  if (res[[1L]] != zuarchive_code("ZUAR_OK")) {
    write_abort(res[[1L]], res[[2L]], out, files, names, call = call)
  }
  if (!file.rename(tmp, out)) {
    zuarchive_abort(
      NULL,
      sprintf("Cannot write %s.", shown(path)),
      path = out,
      call = call
    )
  }
  invisible(path)
}

# The archive's absolute path; its directory must exist.
write_destination <- function(path, call) {
  if (!is.character(path) || length(path) != 1L || is.na(path) ||
    !nzchar(path)) {
    zuarchive_abort(
      "path",
      "`path` must be a single non-empty string: where to write the archive.",
      path = NA_character_,
      call = call
    )
  }
  out <- normalizePath(path.expand(path), mustWork = FALSE)
  if (dir.exists(out)) {
    zuarchive_abort(
      "path",
      sprintf("`path` names a directory, not a file: %s.", shown(path)),
      path = out,
      call = call
    )
  }
  if (!dir.exists(dirname(out))) {
    zuarchive_abort(
      "not_found",
      sprintf("No directory to write %s in.", shown(path)),
      path = out,
      call = call
    )
  }
  out
}

write_format <- function(format, call) {
  if (!is.character(format) || length(format) != 1L || is.na(format) ||
    !format %in% c("zip", "tar")) {
    zuarchive_abort("format", "`format` must be \"zip\".", call = call)
  }
  if (!identical(format, "zip")) {
    zuarchive_abort(
      "format",
      "Writing tar archives is not supported yet: this version writes ZIP.",
      call = call
    )
  }
  invisible(format)
}

write_sources <- function(files, call) {
  if (!is.character(files) || anyNA(files) || !all(nzchar(files))) {
    zuarchive_abort(
      "path",
      "`files` must be a character vector of paths, with no NA or empty string.",
      path = NA_character_,
      call = call
    )
  }
  full <- path.expand(files)
  for (i in seq_along(full)) {
    if (dir.exists(full[[i]])) {
      zuarchive_abort(
        "path",
        sprintf(
          "`files` names a directory, not a file: %s. List the files in it instead.",
          shown(files[[i]])
        ),
        path = full[[i]],
        call = call
      )
    }
    if (!file.exists(full[[i]])) {
      zuarchive_abort(
        "not_found",
        sprintf("No file at %s.", shown(files[[i]])),
        path = full[[i]],
        call = call
      )
    }
  }
  full
}

# The names as the list of UTF-8 raw vectors C writes.
write_names <- function(names, n, call) {
  refuse <- function(message, member = NULL) {
    zuarchive_abort("path", message, member = member, call = call)
  }
  if (!is.character(names) || length(names) != n) {
    refuse(sprintf(
      "`names` must be a character vector with one name per file (%d).",
      n
    ))
  }
  if (anyNA(names) || !all(nzchar(names))) {
    refuse("`names` must not hold NA or an empty string.")
  }
  utf8 <- enc2utf8(names)
  bad <- which(!validUTF8(utf8))
  if (length(bad) > 0L) {
    refuse(
      sprintf("Name %s is not valid in its encoding.", shown(names[[bad[[1L]]]])),
      member = names[[bad[[1L]]]]
    )
  }
  key <- lapply(utf8, charToRaw)
  long <- which(lengths(key) > zuarchive_code("ZUAR_ZIP_NAME_MAX"))
  if (length(long) > 0L) {
    refuse(
      sprintf(
        "Name %d is %d bytes long; a ZIP member name holds at most %d.",
        long[[1L]],
        length(key[[long[[1L]]]]),
        zuarchive_code("ZUAR_ZIP_NAME_MAX")
      ),
      member = names[[long[[1L]]]]
    )
  }
  clean <- clean_paths(utf8, windows = FALSE)
  for (i in seq_len(n)) {
    if (!clean$ok[[i]]) {
      refuse(
        sprintf(
          "Name %s %s: archive_extract() would refuse it.",
          shown(names[[i]]),
          clean$reason[[i]]
        ),
        member = names[[i]]
      )
    }
    if (!identical(clean$path[[i]], utf8[[i]])) {
      refuse(
        sprintf(
          "Name %s is not in its plain form; write it as %s.",
          shown(names[[i]]),
          shown(clean$path[[i]])
        ),
        member = names[[i]]
      )
    }
  }
  dup <- which(duplicated(utf8))
  if (length(dup) > 0L) {
    refuse(
      sprintf(
        "Name %s is given more than once: a ZIP member name must be unique.",
        shown(names[[dup[[1L]]]])
      ),
      member = names[[dup[[1L]]]]
    )
  }
  key
}

# The members' times as whole seconds since 1970 UTC.
write_times <- function(mtime, n, call) {
  fixed <- zuarchive_fixed_time
  if (identical(mtime, "fixed")) {
    return(rep(fixed, n))
  }
  refuse <- function(message) {
    zuarchive_abort("format", message, call = call)
  }
  if (inherits(mtime, "POSIXlt")) {
    mtime <- as.POSIXct(mtime)
  }
  if (!inherits(mtime, "POSIXct")) {
    refuse("`mtime` must be \"fixed\" or a POSIXct of the members' times.")
  }
  if (!(length(mtime) == 1L || length(mtime) == n)) {
    refuse(sprintf(
      "`mtime` must have length 1 or one time per file (%d), not %d.",
      n,
      length(mtime)
    ))
  }
  secs <- floor(unclass(as.POSIXct(mtime)))
  attributes(secs) <- NULL
  if (anyNA(secs)) {
    refuse("`mtime` must not hold NA.")
  }
  if (any(secs < fixed | secs > zuarchive_last_time)) {
    refuse(paste0(
      "`mtime` must lie from 1980-01-01 00:00:00 to 2107-12-31 23:59:58 ",
      "UTC, the times a ZIP member's MS-DOS date and time can hold."
    ))
  }
  rep_len(secs, n)
}

# 1980-01-01 00:00:00 and 2107-12-31 23:59:58 UTC (ZUAR_ZIPW_FIXED_TIME
# in src/core/zuar_zipw.h): the first and last times MS-DOS fields hold.
zuarchive_fixed_time <- 315532800
zuarchive_last_time <- 4354819198

write_compression <- function(compression, call) {
  if (!is.character(compression) || length(compression) != 1L ||
    is.na(compression) || !compression %in% c("deflate", "stored")) {
    zuarchive_abort(
      "format",
      "`compression` must be \"deflate\" or \"stored\".",
      call = call
    )
  }
  identical(compression, "deflate")
}

# The writer's failures: of one member (`failed` its position) or of the
# archive as a whole (0).
write_abort <- function(status, failed, out, files, members, call) {
  codes <- zuarchive_codes()
  if (status == codes[["ZUAR_E_NOMEM"]]) {
    stop("zuarchive: out of memory", call. = FALSE)
  }
  if (failed == 0) {
    if (status == codes[["ZUAR_E_UNWRITABLE"]]) {
      zuarchive_abort(
        "format",
        sprintf(
          "Cannot write %s: the members do not fit in a ZIP archive.",
          shown(out)
        ),
        path = out,
        call = call
      )
    }
    zuarchive_abort(
      NULL,
      sprintf("Cannot write %s.", shown(out)),
      path = out,
      call = call
    )
  }
  file <- files[[failed]]
  member <- members[[failed]]
  switch(
    names(codes)[match(status, codes)],
    ZUAR_E_OPEN = ,
    ZUAR_E_READ = zuarchive_abort(
      "not_found",
      sprintf(
        "Cannot read %s whole: it cannot be opened or read, or it changed size while being archived.",
        shown(file)
      ),
      path = file,
      member = member,
      call = call
    ),
    ZUAR_E_UNWRITABLE = zuarchive_abort(
      "format",
      sprintf(
        paste0(
          "Cannot write member %s: at its size and place in the archive, ",
          "the ZIP64 fields miniz writes would read back wrong. Write it ",
          "with compression = \"stored\", or first in the archive."
        ),
        shown(member)
      ),
      path = file,
      member = member,
      call = call
    ),
    zuarchive_abort(
      NULL,
      sprintf("Cannot write %s (at member %s).", shown(out), shown(member)),
      path = out,
      member = member,
      call = call
    )
  )
}
