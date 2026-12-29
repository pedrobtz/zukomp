# Helpers of the writer's and the extractor's tests (test-zip-write.R,
# test-extract.R), here rather than at file scope so the suite runs
# shuffled.

# Writes each member's bytes to a file of its own under `dir` and returns
# the paths, in order. `members` is a named list of raw vectors.
member_files <- function(dir, members) {
  paths <- file.path(dir, sprintf("src-%03d.bin", seq_along(members)))
  for (i in seq_along(members)) {
    writeBin(members[[i]], paths[[i]])
  }
  paths
}

# The members the writer's oracle tests archive: empty, one to four bytes
# (DEFLATE stores three or fewer), text that compresses, seeded random
# bytes that do not, and names that are nested, spaced and non-ASCII.
write_corpus <- function() {
  withr::with_seed(20261202, {
    random <- as.raw(sample.int(256L, 100000L, replace = TRUE) - 1L)
  })
  text <- charToRaw(paste(
    sprintf("line %05d of a member that compresses well\n", 1:2000),
    collapse = ""
  ))
  setNames(
    list(
      raw(0),
      as.raw(0x41),
      as.raw(c(1, 2, 3)),
      as.raw(c(1, 2, 3, 4)),
      text,
      random,
      charToRaw("spaced\n"),
      charToRaw("UTF-8 name\n"),
      charToRaw("CJK name\n")
    ),
    c(
      "empty.txt",
      "one.bin",
      "three.bin",
      "four.bin",
      "a/b/c/text.txt",
      "random.bin",
      "with space.txt",
      "caf\u00e9/na\u00efve.txt",
      "\u65e5\u672c/\u8a9e.txt"
    )
  )
}

# The ZIP's own record of itself, read field by field from APPNOTE.TXT
# 6.3.10 (4.3.7, 4.3.12, 4.3.14 to 4.3.16), independently of zuarchive's
# reader: each central directory entry, the local header it points to, and
# whether the ZIP64 end records are there. Enough for archives the writer
# makes (no comments; ZIP64 extra fields where APPNOTE.TXT 4.5.3 puts them).
zip_layout <- function(src, entries = TRUE) {
  # src is a raw vector, or a path whose bytes are read where needed, so a
  # 4 GiB archive is never read whole.
  if (is.raw(src)) {
    n <- length(src)
    get <- function(at, k) src[at + seq_len(k)]
  } else {
    n <- file.size(src)
    con <- file(src, "rb")
    on.exit(close(con))
    get <- function(at, k) {
      seek(con, at)
      readBin(con, "raw", k)
    }
  }
  num <- function(at, k) sum(as.double(get(at, k)) * 256^(seq_len(k) - 1))
  u16 <- function(at) num(at, 2)
  u32 <- function(at) num(at, 4)
  u64 <- function(at) num(at, 8)
  eocd <- n - 22
  stopifnot(u32(eocd) == 0x06054b50)
  count <- u16(eocd + 10)
  cd_ofs <- u32(eocd + 16)
  zip64 <- n >= 42 && u32(eocd - 20) == 0x07064b50
  if (zip64) {
    rec <- u64(eocd - 20 + 8)
    stopifnot(u32(rec) == 0x06064b50)
    count <- u64(rec + 32)
    cd_ofs <- u64(rec + 48)
  }
  if (!isTRUE(entries)) {
    return(list(entries = NULL, zip64 = zip64, count = count))
  }
  at <- cd_ofs
  out <- vector("list", count)
  for (i in seq_len(count)) {
    stopifnot(u32(at) == 0x02014b50)
    name_len <- u16(at + 28)
    extra_len <- u16(at + 30)
    comment_len <- u16(at + 32)
    e <- list(
      made_by = u16(at + 4),
      needed = u16(at + 6),
      flags = u16(at + 8),
      method = u16(at + 10),
      dos_time = u16(at + 12),
      dos_date = u16(at + 14),
      crc = u32(at + 16),
      compressed = u32(at + 20),
      size = u32(at + 24),
      extra_len = extra_len,
      comment_len = comment_len,
      internal = u16(at + 36),
      external = u32(at + 38),
      offset = u32(at + 42),
      name = rawToChar(get(at + 46, name_len))
    )
    Encoding(e$name) <- "UTF-8"
    # APPNOTE.TXT 4.5.3: the ZIP64 extra field holds, in order, each of
    # size, compressed size and offset whose own field is all ones.
    extra <- if (extra_len > 0) get(at + 46 + name_len, extra_len) else raw(0)
    e$extra_ids <- numeric(0)
    k <- 0
    while (k + 4 <= length(extra)) {
      id <- as.double(extra[k + 1]) + 256 * as.double(extra[k + 2])
      len <- as.double(extra[k + 3]) + 256 * as.double(extra[k + 4])
      e$extra_ids <- c(e$extra_ids, id)
      if (id == 0x0001) {
        p <- k + 4
        for (f in c("size", "compressed", "offset")) {
          if (e[[f]] == 0xFFFFFFFF) {
            e[[f]] <- sum(as.double(extra[p + 1:8]) * 256^(0:7))
            p <- p + 8
          }
        }
      }
      k <- k + 4 + len
    }
    lh <- e$offset
    stopifnot(u32(lh) == 0x04034b50)
    e$local_flags <- u16(lh + 6)
    e$local_method <- u16(lh + 8)
    e$local_time <- u16(lh + 10)
    e$local_date <- u16(lh + 12)
    e$local_crc <- u32(lh + 14)
    e$local_extra_len <- u16(lh + 28)
    out[[i]] <- e
    at <- at + 46 + name_len + extra_len + comment_len
  }
  list(entries = out, zip64 = zip64, count = count)
}

# The MS-DOS date and time fields (APPNOTE.TXT 4.4.6) of a time, read as
# its UTC wall-clock time: what the writer must store.
dos_fields <- function(time) {
  lt <- as.POSIXlt(time, tz = "UTC")
  list(
    date = (lt$year + 1900 - 1980) * 512 + (lt$mon + 1) * 32 + lt$mday,
    time = lt$hour * 2048 + lt$min * 32 + floor(lt$sec) %/% 2
  )
}

# A system tool for the writer's oracle. Where the tool is missing, or is a
# codec that cannot round-trip a probe, the test is skipped, unless
# ZUARCHIVE_SYSTEM_TOOLS is "required" (the coverage job sets it, after
# installing the tools), where it fails instead.
system_tool <- function(name) {
  path <- switch(
    name,
    bsdtar = bsdtar_path(),
    gnutar = gnutar_path(),
    Sys.which(name)[[1L]]
  )
  why <- if (!nzchar(path)) {
    "is not available"
  } else if (name %in% c("gzip", "zstd", "lz4") && !codec_tool_works(path)) {
    # The R-devel ASan container's zstd refuses to start: "incorrect
    # library version (expecting : 1.5.7 ; actual : 1.6.0)".
    "cannot round-trip a probe"
  }
  if (!is.null(why)) {
    if (identical(Sys.getenv("ZUARCHIVE_SYSTEM_TOOLS"), "required")) {
      stop(sprintf("system tool `%s` is required here but %s", name, why))
    }
    skip(sprintf("system tool `%s` %s", name, why))
  }
  unname(path)
}

# Does a gzip, zstd or lz4 command compress a probe and give it back?
codec_tool_works <- function(path) {
  src <- withr::local_tempfile()
  packed <- withr::local_tempfile()
  back <- withr::local_tempfile()
  writeLines("zuarchive probe", src)
  run <- function(args, stdout) {
    identical(suppressWarnings(tryCatch(
      system2(path, args, stdout = stdout, stderr = FALSE),
      error = function(e) 1L
    )), 0L)
  }
  run(c("-c", shQuote(src)), packed) &&
    run(c("-d", "-c", shQuote(packed)), back) &&
    identical(read_bytes(back), read_bytes(src))
}

# bsdtar by its own name, or a `tar` that is bsdtar (macOS's and
# Windows's).
bsdtar_path <- function() {
  path <- Sys.which("bsdtar")[[1L]]
  if (nzchar(path)) {
    return(path)
  }
  tar <- Sys.which("tar")[[1L]]
  if (nzchar(tar)) {
    v <- suppressWarnings(tryCatch(
      system2(tar, "--version", stdout = TRUE, stderr = TRUE),
      error = function(e) ""
    ))
    if (any(grepl("bsdtar", v, fixed = TRUE))) {
      return(tar)
    }
  }
  ""
}

# A member's bytes as a system tool prints them: `args` with stdout to a
# file, read back whole.
tool_bytes <- function(tool, args) {
  out <- withr::local_tempfile()
  status <- system2(tool, args, stdout = out, stderr = FALSE)
  if (!identical(status, 0L)) {
    stop(sprintf("%s %s exited with %s", tool, paste(args, collapse = " "), status))
  }
  read_bytes(out)
}

sha256_file <- function(path) {
  unname(tools::sha256sum(path))
}

# Is there room for the 4 GiB ZIP64 tests: an archive and its extraction,
# 8 GiB with some to spare, where `dir` is?
free_bytes <- function(dir) {
  out <- suppressWarnings(tryCatch(
    system2("df", c("-k", shQuote(dir)), stdout = TRUE, stderr = FALSE),
    error = function(e) character(0)
  ))
  if (length(out) < 2L) {
    return(NA_real_)
  }
  fields <- strsplit(trimws(out[[length(out)]]), "[[:space:]]+")[[1L]]
  as.double(fields[[4L]]) * 1024
}

# The 4 GiB tests write two 4 GiB files per case: they run where
# R CMD check runs on CI (R_ACTIONS_WORKFLOW "r-cmd-check": the quick
# profile's Ubuntu and clang23 legs, the full profile's Linux and macOS
# legs) and by hand with ZUARCHIVE_BIG_TESTS=true, and are skipped on
# CRAN, on Windows (no sparse files to make the input from) and under the
# slow harnesses (valgrind, sanitizers, gctorture), where they would take
# most of the budget for no extra check of the C.
skip_unless_big_tests <- function() {
  skip_on_cran()
  skip_on_os("windows")
  wf <- Sys.getenv("R_ACTIONS_WORKFLOW")
  skip_if(
    !(identical(wf, "r-cmd-check") ||
      identical(Sys.getenv("ZUARCHIVE_BIG_TESTS"), "true")),
    "4 GiB tests: set ZUARCHIVE_BIG_TESTS=true (R CMD check on CI runs them)"
  )
  skip_if(under_valgrind(), "under valgrind")
}

# A file of `size` bytes, sparse where the file system allows, all zeros
# but its last 16 bytes, "ZUARCHIVE-TAIL!!".
sparse_file <- function(path, size) {
  con <- file(path, "wb")
  on.exit(close(con))
  seek(con, size - 16, rw = "write")
  writeBin(charToRaw("ZUARCHIVE-TAIL!!"), con)
  invisible(path)
}

# The last 16 bytes of a file.
file_tail <- function(path) {
  con <- file(path, "rb")
  on.exit(close(con))
  seek(con, file.size(path) - 16)
  readBin(con, "raw", 16)
}

# Every file and directory under `dir`, relative, sorted: a listing to
# compare before and after.
tree <- function(dir) {
  sort(list.files(
    dir,
    recursive = TRUE,
    all.files = TRUE,
    include.dirs = TRUE,
    no.. = TRUE
  ))
}

# ---- test-extract.R --------------------------------------------------

traversal <- function(name) test_path("fixtures-archive", "traversal", name)

# The traversal corpus: each fixture, whether it is refused on this
# platform, and where its bad member would have landed (relative to the
# directory around exdir, or absolute).
traversal_cases <- function(windows = .Platform$OS.type == "windows") {
  list(
    "dotdot.zip" = TRUE,
    "dotdot-inner.zip" = TRUE,
    "absolute.zip" = TRUE,
    "drive.zip" = TRUE,
    "drive-relative.zip" = TRUE,
    "backslash.zip" = TRUE,
    "nul-byte.zip" = TRUE,
    "duplicate.zip" = TRUE,
    "duplicate-clean.zip" = TRUE,
    "file-dir.zip" = TRUE,
    "symlink.zip" = TRUE,
    "windows-device.zip" = windows,
    "windows-trailing.zip" = windows
  )
}

# A ZIP of `members` (a named list of raw vectors), stored, built field by
# field.
zip_of <- function(members, ...) {
  zip_build(lapply(names(members), function(n) zip_member(n, members[[n]], ...)))
}

# Does the file system under `dir` ignore case (macOS's and Windows's
# defaults do)?
case_insensitive <- function(dir) {
  probe <- file.path(dir, "CaseProbe")
  writeLines("", probe)
  on.exit(unlink(probe))
  file.exists(file.path(dir, "caseprobe"))
}
