# Helpers for the tar tests (roadmap Stage 5): the hostile cases, the
# reference readers, and small builders.

# The hostile tar archives in fixtures/hostile/ (tools/fixtures/make-fixtures.R
# says what each breaks): `list` is the subclass listing raises, or "ok";
# then `member` and the subclass reading it raises (`read`), and the
# subclass extraction raises with links = FALSE and TRUE (`extract`).
hostile_tar_cases <- list(
  "tar-checksum.tar" = list(list = "malformed"),
  "tar-size-text.tar" = list(list = "malformed"),
  "tar-size-overflow.tar" = list(list = "malformed"),
  "tar-size-negative.tar" = list(list = "malformed"),
  "tar-pax-length.tar" = list(list = "malformed"),
  "tar-truncated.tar" = list(list = "malformed"),
  "tar-longname-orphan.tar" = list(list = "malformed"),
  "tar-zero-then-data.tar" = list(list = "malformed"),
  "tar-pax-nul-path.tar" = list(list = "path"),
  "tar-gzip.tar.gz" = list(list = "format"),
  "tar-duplicate.tar" = list(list = "ok", member = "a.txt", read = "malformed", extract = "path"),
  "tar-pax-traversal.tar" = list(
    list = "ok",
    member = "../zuarchive-evil.txt",
    read = "ok",
    extract = "path"
  ),
  "tar-symlink-out.tar" = list(list = "ok", member = "link", read = "ok", extract = "path"),
  "tar-symlink-absolute.tar" = list(list = "ok", member = "link", read = "ok", extract = "path"),
  "tar-symlink-through.tar" = list(list = "ok", member = "up", read = "ok", extract = "path"),
  "tar-hardlink-out.tar" = list(list = "ok", member = "hard", read = "ok", extract = "path")
)

# GNU tar by its Homebrew name, or a `tar` that is GNU's (Linux's).
gnutar_path <- function() {
  gtar <- Sys.which("gtar")[[1L]]
  if (nzchar(gtar)) {
    return(gtar)
  }
  tar <- Sys.which("tar")[[1L]]
  if (nzchar(tar)) {
    v <- suppressWarnings(tryCatch(
      system2(tar, "--version", stdout = TRUE, stderr = TRUE),
      error = function(e) ""
    ))
    if (any(grepl("GNU tar", v, fixed = TRUE))) {
      return(tar)
    }
  }
  ""
}

# utils::untar()'s own reader (tar = "internal"), which warns that it is
# reading pax headers, and on Windows that it copies symbolic links; those
# warnings are the reader's, not a failure.
untar_internal <- function(tarfile, ...) {
  withCallingHandlers(
    utils::untar(tarfile, tar = "internal", ...),
    warning = function(w) {
      # On Windows it restores a symbolic link as a copy, or not at all
      # when the copy's source comes later; also the reader's own say.
      if (grepl("pax extended headers|GNU extension|restor(e|ing) symbolic link", conditionMessage(w))) {
        invokeRestart("muffleWarning")
      }
    }
  )
}

# Every regular file under dir, relative to it, with its bytes: what an
# extraction wrote. Symbolic links are listed apart with their targets.
tree_files <- function(dir) {
  all <- list.files(dir, recursive = TRUE, all.files = TRUE, include.dirs = FALSE)
  link <- nzchar(Sys.readlink(file.path(dir, all)))
  files <- all[!link & !dir.exists(file.path(dir, all))]
  list(
    files = setNames(lapply(file.path(dir, files), read_bytes), files),
    links = setNames(Sys.readlink(file.path(dir, all[link])), all[link])
  )
}

# The archive's members as C lists them, `link` included.
tar_members <- function(z) {
  zuarchive:::list_members(z, "tar", call = NULL)
}

# A pax header holding one "comment" record whose data is exactly n bytes.
pax_of_size <- function(n) {
  # "<len> comment=<x...>\n": find the value length that makes the record n.
  fixed <- nchar(" comment=\n")
  for (digits in 1:8) {
    v <- n - digits - fixed
    if (v >= 0 && nchar(as.character(n)) == digits) {
      rec <- c(
        charToRaw(as.character(n)),
        charToRaw(" comment="),
        rep(charToRaw("x"), v),
        charToRaw("\n")
      )
      stopifnot(length(rec) == n)
      return(tar_pax(rec))
    }
  }
  stop("no record of ", n, " bytes")
}

# A tar archive's headers, read block by block from POSIX.1-2017's ustar
# and pax layouts, independently of zuarchive's reader: each header's
# fields as the bytes hold them, the checksum recomputed, and a pax
# header's records. Enough for archives the writer makes (octal numbers,
# no prefix).
tar_layout <- function(bytes) {
  field <- function(h, at, n) h[at + seq_len(n)]
  text <- function(b) rawToChar(b[seq_len(match(as.raw(0), c(b, as.raw(0))) - 1L)])
  octal <- function(b) {
    d <- as.numeric(strsplit(gsub(" ", "", text(b), fixed = TRUE), "")[[1]])
    sum(d * 8^rev(seq_along(d) - 1))
  }
  out <- list()
  at <- 0
  zeros <- 0
  while (at + 512 <= length(bytes)) {
    h <- bytes[at + seq_len(512)]
    at <- at + 512
    if (all(h == 0)) {
      zeros <- zeros + 1
      next
    }
    sum_field <- field(h, 148, 8)
    counted <- h
    counted[149:156] <- charToRaw("        ")
    size <- octal(field(h, 124, 12))
    data <- if (size > 0) bytes[at + seq_len(size)] else raw(0)
    at <- at + ceiling(size / 512) * 512
    out[[length(out) + 1L]] <- list(
      name_raw = field(h, 0, 100),
      name = text(field(h, 0, 100)),
      mode = text(field(h, 100, 8)),
      uid = text(field(h, 108, 8)),
      gid = text(field(h, 116, 8)),
      size = size,
      size_field = text(field(h, 124, 12)),
      mtime = octal(field(h, 136, 12)),
      checksum_ok = octal(sum_field) == sum(as.integer(counted)),
      checksum_field = sum_field,
      type = rawToChar(field(h, 156, 1)),
      link = text(field(h, 157, 100)),
      magic = field(h, 257, 6),
      version = field(h, 263, 2),
      uname = text(field(h, 265, 32)),
      gname = text(field(h, 297, 32)),
      prefix = text(field(h, 345, 155)),
      data = data
    )
  }
  list(headers = out, zeros = zeros, tail = length(bytes) - at)
}

# A pax header's records, "len key=value\n", as a named list of raw values.
pax_records <- function(data) {
  out <- list()
  while (length(data) > 0) {
    sp <- match(charToRaw(" "), data)
    n <- as.integer(rawToChar(data[seq_len(sp - 1L)]))
    rec <- data[(sp + 1L):(n - 1L)]
    eq <- match(charToRaw("="), rec)
    out[[rawToChar(rec[seq_len(eq - 1L)])]] <- rec[-seq_len(eq)]
    data <- data[-seq_len(n)]
  }
  out
}

# A ZIP symbolic link member: Unix "version made by" and S_IFLNK | 0777 in
# the external attributes (APPNOTE.TXT 4.4.2, 4.4.15), the target as data.
zip_symlink <- function(name, target) {
  zip_member(
    name,
    charToRaw(target),
    made_by = 3 * 256 + 20,
    external = (0xA000 + 0x1FF) * 65536
  )
}

# Creates symbolic links on Windows only with a privilege the process may
# not hold: TRUE where links = TRUE can write one here.
can_symlink <- function() {
  if (.Platform$OS.type != "windows") {
    return(TRUE)
  }
  dir <- withr::local_tempdir()
  writeLines("x", file.path(dir, "t"))
  suppressWarnings(file.symlink(file.path(dir, "t"), file.path(dir, "l")))
}

# Checks one tar archive under `limits` by every route (raw, path) and
# reader (list, read, stream, extract): those in `refused` raise
# zuarchive_error_limit naming `limit`, the others give `member`'s `data`.
expect_tar_limit <- function(bytes, limits, member, data, refused = NULL, limit = NULL, info = "") {
  path <- withr::local_tempfile(fileext = ".tar")
  writeBin(bytes, path)
  for (route in c("raw", "path")) {
    z <- archive_open(if (route == "raw") bytes else path, format = "tar", limits = limits)
    run <- list(
      list = function() archive_list(z),
      read = function() archive_read(z, member),
      stream = function() {
        got <- raw(0)
        archive_stream(z, member, function(chunk) got <<- c(got, chunk), chunk_size = 7)
        got
      },
      extract = function() {
        ex <- withr::local_tempdir()
        archive_extract(z, ex, members = member)
        read_bytes(file.path(ex, member))
      }
    )
    for (reader in names(run)) {
      where <- paste(info, route, reader)
      if (reader %in% refused) {
        err <- expect_error(run[[reader]](), class = "zuarchive_error_limit", info = where)
        expect_identical(err$limit, limit, info = where)
      } else {
        got <- run[[reader]]()
        if (reader != "list") expect_identical(got, data, info = where)
      }
    }
  }
}

# A name of exactly n ASCII bytes, in directories of ten bytes each.
name_of <- function(n) {
  paste0(substr(strrep("abcdefghi/", 30), 1, n - 1), "z")
}

# A symbolic link at path holding target. Sys.readlink() reads nothing on
# Windows, so there the link is checked to exist; the tests read through
# it besides.
expect_symlink <- function(path, target) {
  if (.Platform$OS.type == "windows") {
    expect_true(file.exists(path), label = path)
  } else {
    expect_identical(Sys.readlink(path), target, label = path)
  }
}

# The environment a system tar runs in: a UTF-8 locale where one can be
# named (POSIX), so it prints and creates names as their bytes; Windows's
# system2() takes none.
tool_env <- function() {
  if (.Platform$OS.type == "windows") character() else "LC_ALL=C.UTF-8"
}

# Removes symbolic links when the calling test ends, before its temporary
# directory goes: R's unlink() cannot remove a directory symbolic link on
# Windows ("mismatch between the tag ... in the reparse point"), which
# cmd's rmdir can. Elsewhere unlink() removes links, so nothing is needed.
remove_links_on_exit <- function(paths, env = parent.frame()) {
  if (.Platform$OS.type != "windows") {
    return(invisible())
  }
  withr::defer(
    for (p in paths) {
      w <- gsub("/", "\\\\", p)
      if (dir.exists(p)) {
        system2("cmd", c("/c", "rmdir", shQuote(w, type = "cmd")), stdout = FALSE, stderr = FALSE)
      } else {
        unlink(p)
      }
    },
    envir = env
  )
}

# A tool's listing, one name a line, read from a file rather than through
# system2(stdout = TRUE): on Windows that splits a long line into pieces
# (a 65535-byte name came back as several), and it re-encodes. Lines end
# in "\n" or "\r\n"; names are UTF-8.
tool_lines <- function(tool, args, env = character()) {
  out <- withr::local_tempfile()
  status <- system2(tool, args, stdout = out, stderr = FALSE, env = env)
  if (!identical(status, 0L)) {
    stop(sprintf("%s %s exited with %s", tool, paste(args, collapse = " "), status))
  }
  bytes <- read_bytes(out)
  lines <- strsplit(rawToChar(bytes), "\n", fixed = TRUE)[[1L]]
  lines <- sub("\r$", "", lines)
  Encoding(lines) <- "UTF-8"
  lines
}
