#' Extract an archive
#'
#' `archive_extract()` writes members of a ZIP archive under a directory,
#' and never anywhere else: every member's path is checked before anything
#' is written, and a member whose path could land outside `exdir` refuses
#' the whole extraction.
#'
#' **Paths.** A member name is split on `/`, and empty and `.` components
#' are dropped (`a//./b` is written as `a/b`). The extraction is refused,
#' before anything is written, when a member to extract has a name with a
#' `..` component, a leading `/` (an absolute path), a backslash (a
#' separator on Windows), a colon (a drive letter such as `C:`, or a Windows
#' stream), a NUL byte, or nothing left once cleaned; and on Windows, also a
#' name that Windows would alias: a device name such as `CON` or `aux.c`, or
#' a component ending in a dot or a space. Symbolic links are refused, as
#' are two members that clean to the same path, and a member whose path
#' another member needs as a directory.
#'
#' **Nothing is overwritten.** Each file is created anew: a file, directory
#' or link already at a member's path refuses that member, and so does a
#' symbolic link among the directories above it. On a file system that
#' ignores case, two names differing only in case are caught this way, when
#' the second is written. Directories that exist already are used.
#'
#' **Checked first.** Before anything is written, every member to extract is
#' checked as [archive_read()] checks it: limits, encryption, compression
#' method. A member found corrupt while it is written (a CRC-32 mismatch, a
#' broken DEFLATE stream) stops the extraction: its file is removed, and
#' the members written before it stay, listed in the condition's `written`
#' field.
#'
#' Member times and permissions are not restored: each file is written as
#' the process creates files.
#'
#' @param x A handle from [archive_open()], or what it takes: a path to an
#'   archive or a raw vector holding one (opened with the default
#'   [archive_limits()]).
#' @param exdir The directory to write into: a single path. It is created if
#'   it does not exist.
#' @param members `NULL` to extract every member, or the names of the
#'   members to extract, as [archive_list()] shows them.
#'
#' @return The paths written, invisibly: `exdir` joined with each extracted
#'   member's cleaned name, in the archive's order. Directory members are
#'   included.
#'
#' @section Conditions:
#' Every refusal is an error of class `zuarchive_error` and a subclass.
#' Those of [archive_open()] and [archive_read()], and:
#'
#' * `zuarchive_error_path`: a member's name is not a safe relative path,
#'   two members would be written to one path, a member is a symbolic
#'   link, something is already at a member's path; `exdir` is not a single
#'   path or names a file; `members` is not a character vector without `NA`
#'   or repeated names.
#' * `zuarchive_error_not_found`: a name in `members` is no member of the
#'   archive.
#' * `zuarchive_error_format`: the archive is not a ZIP. Compound File
#'   stream names may hold control characters that some file systems
#'   cannot store, so this version reads them with [archive_read()] only.
#'
#' A failure to create a directory or write a file raises `zuarchive_error`
#' with no subclass. Each condition carries `member`, the member's name,
#' where one member is at fault, and `written`, the paths written before
#' the failure.
#'
#' @seealso [archive_write()], [archive_read()]
#' @export
#' @examples
#' zip <- system.file("extdata", "hello.zip", package = "zuarchive")
#' out <- tempfile()
#' archive_extract(zip, out)
#' readLines(file.path(out, "hello.txt"), warn = FALSE)
archive_extract <- function(x, exdir, members = NULL) {
  call <- sys.call()
  z <- if (inherits(x, "zuarchive_handle")) x else open_handle(x, call = call)
  reader_handle(z, formats = "zip", call = call)
  path <- handle_path(z)

  res <- .Call(C_zuarchive_zip_list, z)
  if (res[[1L]] != zuarchive_code("ZUAR_OK")) {
    abort_status(res[[1L]], path = path, call = call)
  }
  listed <- res[[2L]]
  take <- extract_selection(listed$name, members, path, call = call)
  names <- listed$name[take]
  types <- type_name(listed$type[take])

  refuse <- function(message, member, ...) {
    zuarchive_abort(
      "path",
      message,
      path = path,
      member = member,
      written = character(0),
      ...,
      call = call
    )
  }
  link <- which(types == "symlink")
  if (length(link) > 0L) {
    refuse(
      sprintf(
        "Refusing member %s: it is a symbolic link, which zuarchive does not extract.",
        shown(names[[link[[1L]]]])
      ),
      names[[link[[1L]]]]
    )
  }
  clean <- clean_paths(names)
  bad <- which(!clean$ok)
  if (length(bad) > 0L) {
    i <- bad[[1L]]
    refuse(
      sprintf(
        "Refusing member %s: its name %s, so it could be written outside `exdir`.",
        shown(names[[i]]),
        clean$reason[[i]]
      ),
      names[[i]],
      reason = clean$reason[[i]]
    )
  }
  rel <- clean$path
  dup <- which(duplicated(rel))
  if (length(dup) > 0L) {
    i <- dup[[1L]]
    first <- match(rel[[i]], rel)
    refuse(
      sprintf(
        "Refusing members %s and %s: both would be written to %s.",
        shown(names[[first]]),
        shown(names[[i]]),
        shown(rel[[i]])
      ),
      names[[i]]
    )
  }
  above <- which(types != "directory" & rel %in% path_parents(rel))
  if (length(above) > 0L) {
    i <- above[[1L]]
    refuse(
      sprintf(
        "Refusing member %s: it is a file, and another member needs %s as a directory.",
        shown(names[[i]]),
        shown(rel[[i]])
      ),
      names[[i]]
    )
  }

  dir <- extract_exdir(exdir, call = call)
  written <- file.path(exdir, rel)
  out <- .Call(
    C_zuarchive_zip_extract,
    z,
    enc2native(dir),
    as.integer(take - 1L),
    lapply(names, function(n) charToRaw(enc2utf8(n))),
    lapply(rel, charToRaw),
    types == "directory"
  )
  status <- out[[1L]]
  if (status != zuarchive_code("ZUAR_OK")) {
    failed <- out[[3L]]
    member <- if (failed > 0) names[[failed]] else NULL
    target <- if (failed > 0) written[[failed]] else path
    done <- written[seq_len(out[[2L]])]
    if (status == zuarchive_code("ZUAR_E_EXISTS")) {
      zuarchive_abort(
        "path",
        sprintf(
          paste0(
            "Refusing to write member %s to %s: a file, directory or link ",
            "is already there, or on the way there (a file system that ",
            "ignores case folds two names into one)."
          ),
          shown(member),
          shown(target)
        ),
        path = target,
        member = member,
        written = done,
        call = call
      )
    }
    if (status == zuarchive_code("ZUAR_E_WRITE")) {
      zuarchive_abort(
        NULL,
        sprintf("Cannot write member %s to %s.", shown(member), shown(target)),
        path = target,
        member = member,
        written = done,
        call = call
      )
    }
    if (status == zuarchive_code("ZUAR_E_CHANGED")) {
      zuarchive_abort(
        "format",
        sprintf(
          "The archive %s changed while it was being extracted.",
          shown(if (is.na(path)) "in memory" else path)
        ),
        path = path,
        written = done,
        call = call
      )
    }
    tryCatch(
      abort_status(status, path = path, call = call, member = member),
      zuarchive_error = function(e) {
        e$written <- done
        stop(e)
      }
    )
  }
  invisible(written)
}

# The positions (1-based, in central directory order) of the members to
# extract.
extract_selection <- function(listed, members, path, call) {
  if (is.null(members)) {
    return(seq_along(listed))
  }
  if (!is.character(members) || anyNA(members) || !all(nzchar(members))) {
    zuarchive_abort(
      "path",
      "`members` must be NULL or a character vector of member names, with no NA or empty string.",
      path = path,
      call = call
    )
  }
  want <- enc2utf8(members)
  dup <- which(duplicated(want))
  if (length(dup) > 0L) {
    zuarchive_abort(
      "path",
      sprintf("`members` names %s more than once.", shown(members[[dup[[1L]]]])),
      path = path,
      member = members[[dup[[1L]]]],
      call = call
    )
  }
  # Byte for byte, as archive_read() finds a member.
  key <- function(x) vapply(x, function(s) paste(charToRaw(s), collapse = ""), "")
  have <- key(enc2utf8(listed))
  asked <- key(want)
  missing <- which(!asked %in% have)
  if (length(missing) > 0L) {
    m <- members[[missing[[1L]]]]
    zuarchive_abort(
      "not_found",
      sprintf("No member of %s is named %s.", shown(if (is.na(path)) "the archive" else path), shown(m)),
      path = path,
      member = m,
      call = call
    )
  }
  which(have %in% asked)
}

# exdir as an absolute path to an existing directory, created if needed.
extract_exdir <- function(exdir, call) {
  if (!is.character(exdir) || length(exdir) != 1L || is.na(exdir) ||
    !nzchar(exdir)) {
    zuarchive_abort(
      "path",
      "`exdir` must be a single non-empty string: the directory to extract into.",
      path = NA_character_,
      call = call
    )
  }
  dir <- path.expand(exdir)
  if (file.exists(dir) && !dir.exists(dir)) {
    zuarchive_abort(
      "path",
      sprintf("`exdir` names a file, not a directory: %s.", shown(exdir)),
      path = dir,
      call = call
    )
  }
  if (!dir.exists(dir) && !dir.create(dir, recursive = TRUE, showWarnings = FALSE)) {
    zuarchive_abort(
      NULL,
      sprintf("Cannot create the directory %s.", shown(exdir)),
      path = dir,
      call = call
    )
  }
  normalizePath(dir, mustWork = TRUE)
}
