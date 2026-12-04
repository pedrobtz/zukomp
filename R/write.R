#' Write an archive
#'
#' `archive_write()` writes files into a new ZIP or tar archive, one member
#' per file, in the order given. The same files, names, times and
#' compression give the same bytes on every platform: the archive holds
#' nothing about the machine that wrote it.
#'
#' **Reproducible.** Members are written in the order of `files`, with the
#' names given and nothing about the host (no owner, permissions, host
#' times or ZIP extra fields), compressed at a fixed DEFLATE level, and
#' dated by `mtime` alone. With `mtime = "fixed"` (the default) every member
#' is dated 1980-01-01 00:00:00 UTC, the first time a ZIP member can carry,
#' in tar as in ZIP, so writing the same files twice, anywhere, gives
#' identical archives.
#'
#' **tar.** With `format = "tar"` each member is a POSIX ustar header
#' (mode 0644, owner and group 0 with no names) and the file's bytes. A
#' name longer than 100 bytes or not ASCII, and a file of 8 GiB or more, is
#' written with a pax extended header before it, which every current tar
#' reads; the ustar prefix field is never used. The archive ends with the
#' two zero blocks tar requires and is not padded further. Times are whole
#' seconds (a fraction is dropped) from 1970-01-01 00:00:00 to
#' 2242-03-16 12:56:31 UTC, the range of the ustar time field. Members are
#' not compressed: compress the whole archive with another tool if needed.
#'
#' **Times.** A ZIP member's time is the MS-DOS date and time, which has no
#' time zone and a resolution of two seconds. zuarchive stores the UTC
#' date and time of `mtime`, rounded down to an even second, and reads it
#' back as UTC, so [archive_list()] returns it unchanged in any time zone.
#' To date members as the files are, pass `mtime = "file"`.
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
#' once, and cannot also be the directory of another (`"a"` and `"a/b"`).
#'
#' The archive is written to a temporary file beside `path` and renamed into
#' place when it is complete, so a failure leaves no partial archive and
#' does not touch an existing file at `path`.
#'
#' @param path Where to write the archive: a single path. An existing file
#'   there is replaced.
#' @param files The files to archive: a character vector of paths. Each must
#'   be a regular file (or a link to one); a directory, device, FIFO or
#'   socket is refused before any file is opened. May be empty, which writes
#'   an archive with no members.
#' @param format `"zip"` or `"tar"`.
#' @param names The member names, one per file: a character vector as long
#'   as `files`. By default, the files' base names.
#' @param mtime `"fixed"`; `"file"`, each file's own modification time
#'   ([file.mtime()]); or the members' modification times: a `POSIXct`
#'   of length one (for every member) or as long as `files`. Either way
#'   each time must lie from
#'   1980-01-01 00:00:00 to 2107-12-31 23:59:58 UTC for ZIP, or from
#'   1970-01-01 00:00:00 to 2242-03-16 12:56:31 UTC for tar.
#' @param compression `NULL` for the format's default, or how members are
#'   stored. ZIP takes `"deflate"` (the default) or `"stored"`; members of
#'   three bytes or fewer are always stored, as DEFLATE cannot shrink them.
#'   tar takes `"stored"` (the default, as tar does not compress members).
#'
#' @return `path`, invisibly.
#'
#' @section Conditions:
#' Each refusal is an error of class `zuarchive_error` and a subclass:
#'
#' * `zuarchive_error_path`: `path` is not a single path or names a
#'   directory; `files` is not a character vector without `NA` or empty
#'   strings, or names a directory, a device, a FIFO or a socket (anything
#'   but a regular file, or a link to one); `names` is not a character vector as
#'   long as `files`, or holds a name that is `NA`, empty, longer than 65535
#'   bytes (in either format), not a safe relative path in its plain form,
#'   repeated, or the directory of another name (`"a"` with `"a/b"`), which
#'   [archive_extract()] would refuse.
#' * `zuarchive_error_not_found`: a file in `files` does not exist or cannot
#'   be read, or the directory `path` would go in does not exist.
#' * `zuarchive_error_format`: `format`, `mtime` or `compression` is not
#'   one of the values above (with `mtime = "file"`, a file dated outside
#'   the format's range, named in the condition), or `compression` is one
#'   the format cannot use (`"deflate"` for tar); or a member cannot be represented in a ZIP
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
#'   names = c("docs/hello.txt", "docs/data.csv"), mtime = "file")
#' archive_list(archive_open(out))
#'
#' # The same files as a tar archive:
#' tar <- tempfile(fileext = ".tar")
#' archive_write(tar, file.path(src, c("hello.txt", "data.csv")),
#'   format = "tar")
#' archive_list(archive_open(tar))
archive_write <- function(
  path,
  files,
  format = "zip",
  names = basename(files),
  mtime = "fixed",
  compression = NULL
) {
  call <- sys.call()
  out <- write_destination(path, call = call)
  format <- write_format(format, call = call)
  files <- write_sources(files, call = call)
  key <- write_names(names, length(files), format, call = call)
  times <- write_times(mtime, length(files), format, files, names, call = call)
  deflate <- write_compression(compression, format, call = call)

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
  res <- if (identical(format, "tar")) {
    .Call(C_zuarchive_tar_write, tmp, key, files, sizes, times)
  } else {
    .Call(C_zuarchive_zip_write, tmp, key, files, sizes, times, deflate)
  }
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
    zuarchive_abort(
      "format",
      "`format` must be \"zip\" or \"tar\".",
      call = call
    )
  }
  as.vector(format)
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
  # A device, FIFO or socket: opening a FIFO blocks, and a device such as
  # /dev/zero measures 0 bytes and never ends. Refused before any is
  # opened (#50).
  odd <- which(.Call(C_zuarchive_regular, full) %in% FALSE)
  if (length(odd) > 0L) {
    i <- odd[[1L]]
    zuarchive_abort(
      "path",
      sprintf(
        "`files` names something that is not a regular file (a device, FIFO or socket): %s.",
        shown(files[[i]])
      ),
      path = full[[i]],
      call = call
    )
  }
  full
}

# The names as the list of UTF-8 raw vectors C writes. Both formats take
# names of up to 65535 bytes: the ZIP name field's size, and in tar a bound
# that keeps a pax header far under the 1 MiB readers accept.
write_names <- function(names, n, format = "zip", call) {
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
  utf8 <- as_utf8(names)
  bad <- which(is.na(utf8) | !validUTF8(utf8))
  if (length(bad) > 0L) {
    refuse(
      sprintf("Name %s is not valid in its encoding.", shown(names[[bad[[1L]]]])),
      member = names[[bad[[1L]]]]
    )
  }
  key <- lapply(utf8, charToRaw)
  most <- zuarchive_code(
    if (identical(format, "tar")) "ZUAR_TAR_NAME_MAX" else "ZUAR_ZIP_NAME_MAX"
  )
  long <- which(lengths(key) > most)
  if (length(long) > 0L) {
    refuse(
      sprintf(
        "Name %d is %d bytes long; a %s member name written here holds at most %d.",
        long[[1L]],
        length(key[[long[[1L]]]]),
        if (identical(format, "tar")) "tar" else "ZIP",
        most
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
        "Name %s is given more than once: a member name must be unique.",
        shown(names[[dup[[1L]]]])
      ),
      member = names[[dup[[1L]]]]
    )
  }
  # A file whose name another name needs as a directory: archive_extract()
  # would refuse the whole archive (design section 6), so it is not
  # written (#54).
  above <- which(utf8 %in% path_parents(utf8))
  if (length(above) > 0L) {
    i <- above[[1L]]
    refuse(
      sprintf(
        "Name %s is also the directory of another name: archive_extract() would refuse it.",
        shown(names[[i]])
      ),
      member = names[[i]]
    )
  }
  key
}

# The members' times as whole seconds since 1970 UTC. `files` and `names`
# are for mtime = "file", which reads each file's time and names the file
# whose time the format cannot hold.
write_times <- function(mtime, n, format = "zip", files = NULL,
                        names = NULL, call) {
  fixed <- zuarchive_fixed_time
  if (identical(mtime, "fixed")) {
    return(rep(fixed, n))
  }
  from_file <- identical(mtime, "file")
  if (from_file) {
    mtime <- file.mtime(files)
  }
  refuse <- function(message, bad = NULL) {
    if (from_file && length(bad) > 0L) {
      i <- bad[[1L]]
      zuarchive_abort(
        "format",
        sprintf(
          "File %s was last modified at %s UTC, a time %s cannot hold: %s",
          shown(files[[i]]),
          format(mtime[[i]], tz = "UTC", usetz = FALSE),
          if (identical(format, "tar")) "a tar header" else "a ZIP member",
          message
        ),
        path = files[[i]],
        member = names[[i]],
        call = call
      )
    }
    zuarchive_abort("format", message, call = call)
  }
  if (inherits(mtime, "POSIXlt")) {
    mtime <- as.POSIXct(mtime)
  }
  if (!inherits(mtime, "POSIXct")) {
    refuse("`mtime` must be \"fixed\", \"file\" or a POSIXct of the members' times.")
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
    if (from_file) {
      i <- which(is.na(secs))[[1L]]
      zuarchive_abort(
        "not_found",
        sprintf("Cannot read the modification time of %s.", shown(files[[i]])),
        path = files[[i]],
        member = names[[i]],
        call = call
      )
    }
    refuse("`mtime` must not hold NA.")
  }
  if (identical(format, "tar")) {
    bad <- which(secs < 0 | secs > zuarchive_tar_last_time)
    if (length(bad) > 0L) {
      refuse(paste0(
        "`mtime` must lie from 1970-01-01 00:00:00 to 2242-03-16 12:56:31 ",
        "UTC, the times the 11 octal digits of a tar header hold."
      ), bad)
    }
  } else {
    bad <- which(secs < fixed | secs > zuarchive_last_time)
    if (length(bad) > 0L) {
      refuse(paste0(
        "`mtime` must lie from 1980-01-01 00:00:00 to 2107-12-31 23:59:58 ",
        "UTC, the times a ZIP member's MS-DOS date and time can hold."
      ), bad)
    }
  }
  rep_len(secs, n)
}

# 1980-01-01 00:00:00 and 2107-12-31 23:59:58 UTC (ZUAR_ZIPW_FIXED_TIME
# in src/core/zuar_zipw.h): the first and last times MS-DOS fields hold.
zuarchive_fixed_time <- 315532800
zuarchive_last_time <- 4354819198
# 8^11 - 1 seconds, 2242-03-16 12:56:31 UTC (ZUAR_TARW_MAX_TIME in
# src/core/zuar_tarw.h): the last time a ustar mtime field holds.
zuarchive_tar_last_time <- 8589934591

# TRUE to DEFLATE the members. NULL is the format's default: DEFLATE for
# ZIP, stored for tar, whose members are never compressed.
write_compression <- function(compression, format = "zip", call) {
  tar <- identical(format, "tar")
  if (is.null(compression)) {
    return(!tar)
  }
  if (!is.character(compression) || length(compression) != 1L ||
    is.na(compression) || !compression %in% c("deflate", "stored")) {
    zuarchive_abort(
      "format",
      "`compression` must be NULL, \"deflate\" or \"stored\".",
      call = call
    )
  }
  if (tar && identical(compression, "deflate")) {
    zuarchive_abort(
      "format",
      paste0(
        "`compression = \"deflate\"` cannot be used with format = \"tar\": ",
        "tar stores its members as they are. Leave `compression` NULL."
      ),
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
