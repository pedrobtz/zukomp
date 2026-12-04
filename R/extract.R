#' Extract an archive
#'
#' `archive_extract()` writes members of a ZIP or tar archive under a
#' directory, and never anywhere else: every member's path is checked before
#' anything is written, and a member whose path could land outside `exdir`
#' refuses the whole extraction.
#'
#' **Paths.** A member name is split on `/`, and empty and `.` components
#' are dropped (`a//./b` is written as `a/b`). The extraction is refused,
#' before anything is written, when a member to extract has a name with a
#' `..` component, a leading `/` (an absolute path), a backslash (a
#' separator on Windows), a colon (a drive letter such as `C:`, or a Windows
#' stream), a NUL byte, or nothing left once cleaned; and on Windows, also a
#' name that Windows would alias: a device name such as `CON` or `aux.c`, or
#' a component ending in a dot or a space. So are two members that clean to
#' the same path, and a member whose path another member needs as a
#' directory.
#'
#' **Links.** By default (`links = FALSE`) a symbolic link or hard link
#' member refuses the extraction. With `links = TRUE`:
#'
#' * a symbolic link (tar, or ZIP, where the link's target is the member's
#'   bytes) is created when its target, read from the link's own directory,
#'   stays inside `exdir`: not absolute, `..` only at its start and no more
#'   of them than the link has directories above it, and not `exdir`
#'   itself. The target is checked as written, never by following links on
#'   disk, and is written in its plain form (`./a//b` as `a/b`). A member
#'   to be written through a link created earlier is refused, as any link
#'   in the way is.
#' * a tar hard link is written as a copy of the member it names, which
#'   must be a file extracted earlier in the same call.
#'
#' An absolute target, or one leading out of `exdir`, refuses the
#' extraction whatever `links` says. On Windows, creating a symbolic link
#' takes a privilege (or Developer Mode); without it, a symbolic link
#' member raises an error naming the member and the privilege.
#'
#' **Nothing is overwritten.** Each file and link is created anew: a file,
#' directory or link already at a member's path refuses that member, and so
#' does a symbolic link among the directories above it. On a file system
#' that ignores case, two names differing only in case are caught this way,
#' when the second is written. Directories that exist already are used.
#'
#' **Checked first.** Before anything is written, every member to extract is
#' checked as [archive_read()] checks it: limits, encryption, compression
#' method. A member found corrupt while it is written (a CRC-32 mismatch, a
#' broken DEFLATE stream) stops the extraction: its file is removed, and
#' the members written before it stay, listed in the condition's `written`
#' field. A tar archive is walked whole when it is opened, so a tar member
#' cut short by the end of the archive refuses the extraction before
#' anything is written.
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
#' @param links `FALSE` to refuse symbolic and hard link members, or `TRUE`
#'   to write those that stay inside `exdir`, as described above.
#'
#' @return The paths written, invisibly: `exdir` joined with each extracted
#'   member's cleaned name, in the archive's order. Directory and link
#'   members are included. A member is written under the UTF-8 bytes of
#'   its name in every locale; off Windows, in a locale that is not UTF-8,
#'   a path whose name is not ASCII is returned as a native string holding
#'   those bytes, so that [file.exists()] and the rest of R's file
#'   functions find the file.
#'
#' @section Conditions:
#' Every refusal is an error of class `zuarchive_error` and a subclass.
#' Those of [archive_open()] and [archive_read()], and:
#'
#' * `zuarchive_error_path`: a member's name is not a safe relative path,
#'   two members would be written to one path, a member is a link and
#'   `links` is `FALSE`, a link's target leads outside `exdir` or a hard
#'   link names no file extracted before it, a symbolic link cannot be
#'   created for lack of privilege, something is already at a member's
#'   path; `exdir` is not a single path or names a file; `members` is not a
#'   character vector without `NA` or repeated names; `links` is not `TRUE`
#'   or `FALSE`.
#' * `zuarchive_error_not_found`: a name in `members` is no member of the
#'   archive.
#' * `zuarchive_error_format`: the archive is a Compound File, whose stream
#'   names may hold control characters that some file systems cannot store,
#'   so this version reads them with [archive_read()] only; or a tar member
#'   is a device, a FIFO or a sparse file.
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
archive_extract <- function(x, exdir, members = NULL, links = FALSE) {
  call <- sys.call()
  z <- if (inherits(x, "zuarchive_handle")) x else open_handle(x, call = call)
  fmt <- reader_handle(z, formats = c("zip", "tar"), call = call)
  path <- handle_path(z)
  if (!isTRUE(links) && !isFALSE(links)) {
    zuarchive_abort(
      "path",
      "`links` must be TRUE or FALSE: whether to write link members.",
      path = path,
      call = call
    )
  }

  listed <- list_members(z, fmt, call = call)
  take <- extract_selection(listed$name, members, path, call = call)
  names <- listed$name[take]
  types <- type_name(listed$type[take])
  stored_link <- listed$link[take]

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
  link <- which(types %in% c("symlink", "hardlink"))
  if (!links && length(link) > 0L) {
    i <- link[[1L]]
    refuse(
      sprintf(
        "Refusing member %s: it is a %s, and `links` is FALSE.",
        shown(names[[i]]),
        if (types[[i]] == "symlink") "symbolic link" else "hard link"
      ),
      names[[i]]
    )
  }
  other <- which(types == "other")
  if (length(other) > 0L) {
    i <- other[[1L]]
    zuarchive_abort(
      "format",
      sprintf(
        "Refusing member %s: it is a device, FIFO or other member that is not a file, directory or link.",
        shown(names[[i]])
      ),
      path = path,
      member = names[[i]],
      written = character(0),
      call = call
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
        "Refusing member %s: it is a %s, and another member needs %s as a directory.",
        shown(names[[i]]),
        if (types[[i]] == "file") "file" else "link",
        shown(rel[[i]])
      ),
      names[[i]]
    )
  }

  # What C writes for each member: 0 a file (the bytes of member
  # sources[i], 0-based), 1 a directory, 2 a symbolic link, 3 one to a
  # directory (which Windows tells apart), with its target.
  kinds <- ifelse(types == "directory", 1L, 0L)
  sources <- as.integer(take - 1L)
  targets <- rep(list(raw(0)), length(take))
  sym <- which(types == "symlink")
  if (length(sym) > 0L) {
    stored <- if (identical(fmt, "tar")) {
      utf8_raw(stored_link[sym])
    } else {
      # A ZIP link's target is its bytes, read and checked as any member.
      lapply(sym, function(i) {
        res <- .Call(C_zuarchive_zip_read, z, utf8_raw(names[[i]])[[1L]])
        if (res[[1L]] != zuarchive_code("ZUAR_OK")) {
          tryCatch(
            abort_status(res[[1L]], path = path, call = call, member = names[[i]], format = fmt),
            zuarchive_error = function(e) {
              e$written <- character(0)
              stop(e)
            }
          )
        }
        res[[2L]]
      })
    }
    res <- resolve_links(rel[sym], stored)
    bad <- which(!res$ok)
    if (length(bad) > 0L) {
      i <- sym[[bad[[1L]]]]
      refuse(
        sprintf(
          "Refusing member %s: it is a symbolic link whose target %s.",
          shown(names[[i]]),
          res$reason[[bad[[1L]]]]
        ),
        names[[i]],
        reason = res$reason[[bad[[1L]]]]
      )
    }
    dirs <- c(rel[types == "directory"], path_parents(rel))
    kinds[sym] <- ifelse(res$resolved %in% dirs, 3L, 2L)
    targets[sym] <- utf8_raw(res$target)
  }
  for (i in which(types == "hardlink")) {
    to <- clean_paths(stored_link[[i]])
    j <- if (to$ok) match(to$path, rel[seq_len(i - 1L)]) else NA_integer_
    if (is.na(j) || !types[[j]] %in% c("file", "hardlink")) {
      refuse(
        sprintf(
          "Refusing member %s: it is a hard link to %s, which is not a file extracted before it.",
          shown(names[[i]]),
          shown(stored_link[[i]])
        ),
        names[[i]]
      )
    }
    sources[[i]] <- sources[[j]]
  }

  dir <- extract_exdir(exdir, call = call)
  written <- extract_paths(exdir, rel)
  out <- .Call(
    C_zuarchive_extract,
    z,
    dir,
    as.integer(take - 1L),
    utf8_raw(names),
    lapply(rel, charToRaw),
    as.integer(kinds),
    sources,
    targets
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
        if (is.na(path)) {
          "The archive in memory changed while it was being extracted."
        } else {
          sprintf("The archive %s changed while it was being extracted.", shown(path))
        },
        path = path,
        written = done,
        call = call
      )
    }
    tryCatch(
      abort_status(status, path = path, call = call, member = member, format = fmt),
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
  want <- as_utf8(members)
  bad <- which(is.na(want) | !validUTF8(want))
  if (length(bad) > 0L) {
    zuarchive_abort(
      "path",
      sprintf(
        "`members` holds %s, which has no UTF-8 form in this locale: no member is named so.",
        shown(members[[bad[[1L]]]])
      ),
      path = path,
      member = members[[bad[[1L]]]],
      call = call
    )
  }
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
  have <- key(as_utf8(listed))
  asked <- key(want)
  missing <- which(!asked %in% have)
  if (length(missing) > 0L) {
    m <- members[[missing[[1L]]]]
    zuarchive_abort(
      "not_found",
      sprintf(
        "No member of %s is named %s.",
        if (is.na(path)) "the archive" else shown(path),
        shown(m)
      ),
      path = path,
      member = m,
      call = call
    )
  }
  which(have %in% asked)
}

# The paths of the members written, as R's file functions will find them
# (#51). C creates each member under the UTF-8 bytes of its cleaned name,
# in every locale, so an archive extracts to the same names everywhere.
# In a UTF-8 locale, and on Windows (where R converts a UTF-8 string to
# the wide name the core created), file.path() names those files. Off
# Windows in a locale that is not UTF-8, R would translate a UTF-8 path to
# the native encoding before using it, naming another file, or none; there
# a path whose name is not ASCII is returned as the bytes on disk, exdir's
# native ones and the name's UTF-8 ones, as a native string, which R hands
# to the file system unchanged ("bytes" would be refused by file.exists()).
extract_paths <- function(exdir, rel) {
  out <- file.path(exdir, rel)
  if (.Platform$OS.type == "windows" || isTRUE(l10n_info()[["UTF-8"]])) {
    return(out)
  }
  wide <- grepl("[^\001-\177]", rel, useBytes = TRUE)
  if (any(wide)) {
    root <- c(charToRaw(enc2native(exdir)), charToRaw("/"))
    out[wide] <- vapply(
      rel[wide],
      function(r) rawToChar(c(root, charToRaw(r))),
      "",
      USE.NAMES = FALSE
    )
  }
  out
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
