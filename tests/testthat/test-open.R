# archive_open(): what it accepts, and each refusal's class (design
# section 6, as settled for Stage 1 in design section 5).

test_that("archive_open() opens each format from a path and from bytes", {
  for (case in list(
    c("zip-one.zip", "zip"), c("zip-empty.zip", "zip"),
    c("tar-ustar.tar", "tar"), c("tar-gnu.tar", "tar"),
    c("cfb-header.cfb", "cfb")
  )) {
    path <- fixture(case[[1]])
    from_path <- archive_open(path)
    from_raw <- archive_open(read_bytes(path))
    expect_s3_class(from_path, "zuarchive_handle")
    expect_s3_class(from_raw, "zuarchive_handle")
    expect_identical(archive_format(from_path), case[[2]], info = case[[1]])
    expect_identical(archive_format(from_raw), case[[2]], info = case[[1]])
    expect_identical(handle_info(from_path)$source, "path")
    expect_identical(handle_info(from_raw)$source, "raw")
    expect_identical(handle_info(from_raw)$size, as.double(file.size(path)))
  }
})

test_that("a path handle holds the absolute path", {
  dir <- withr::local_tempdir()
  file.copy(fixture("zip-one.zip"), file.path(dir, "a.zip"))
  z <- withr::with_dir(dir, archive_open("a.zip"))
  expect_identical(
    normalizePath(handle_info(z)$path),
    normalizePath(file.path(dir, "a.zip"))
  )
})

test_that("a given format that agrees with the bytes is accepted", {
  z <- archive_open(fixture("zip-one.zip"), format = "zip")
  expect_identical(archive_format(z), "zip")
})

test_that("a given format opens bytes that carry no magic number", {
  # An empty tar archive is two zero blocks and has no ustar magic (POSIX
  # ustar); format = "tar" is how it is opened.
  z <- archive_open(raw(1024), format = "tar")
  expect_identical(archive_format(z), "tar")
  expect_identical(archive_format(raw(1024)), NA_character_)
})

test_that("x that is not a path or a raw vector is zuarchive_error_path", {
  for (x in list(1, 1L, TRUE, NULL, list(), NA, NA_character_, "", c("a", "b"), character())) {
    err <- expect_error(archive_open(x), class = "zuarchive_error_path")
    expect_s3_class(err, "zuarchive_error")
  }
  expect_error(archive_open(withr::local_tempdir()), class = "zuarchive_error_path")
  z <- archive_open(fixture("zip-empty.zip"))
  expect_error(archive_open(z), class = "zuarchive_error_path")
})

test_that("a missing file is zuarchive_error_not_found", {
  missing <- file.path(withr::local_tempdir(), "missing.zip")
  err <- expect_error(archive_open(missing), class = "zuarchive_error_not_found")
  expect_s3_class(err, "zuarchive_error")
  expect_identical(basename(err$path), "missing.zip")
})

test_that("bytes of no known format are zuarchive_error_format", {
  for (x in list(raw(), as.raw(1:3), read_bytes(fixture("random.bin")), fixture("random.bin"))) {
    err <- expect_error(archive_open(x), class = "zuarchive_error_format")
    expect_s3_class(err, "zuarchive_error")
  }
  empty <- file.path(withr::local_tempdir(), "empty")
  file.create(empty)
  expect_error(archive_open(empty), class = "zuarchive_error_format")
})

test_that("a format that contradicts the bytes is zuarchive_error_format", {
  expect_error(archive_open(fixture("zip-one.zip"), format = "tar"),
    class = "zuarchive_error_format"
  )
  expect_error(archive_open(read_bytes(fixture("tar-gnu.tar")), format = "cfb"),
    class = "zuarchive_error_format"
  )
  expect_error(archive_open(fixture("cfb-header.cfb"), format = "zip"),
    class = "zuarchive_error_format"
  )
})

test_that("an unknown or malformed format argument is zuarchive_error_format", {
  for (f in list("rar", "ZIP", "", NA, NA_character_, 1, c("zip", "tar"), character(), list("zip"))) {
    expect_error(archive_open(fixture("zip-one.zip"), format = f),
      class = "zuarchive_error_format"
    )
  }
})

test_that("limits not made by archive_limits() are zuarchive_error_limit", {
  path <- fixture("zip-one.zip")
  for (l in list(NULL, list(), 1, list(max_entries = 1), unclass(archive_limits()))) {
    expect_error(archive_open(path, limits = l), class = "zuarchive_error_limit")
  }
  # Edited after archive_limits() checked it: checked again at open.
  tampered <- archive_limits()
  tampered$max_entries <- -1
  expect_error(archive_open(path, limits = tampered), class = "zuarchive_error_limit")
  tampered <- archive_limits()
  tampered$max_ratio <- Inf
  expect_error(archive_open(path, limits = tampered), class = "zuarchive_error_limit")
  reordered <- archive_limits()[c(2, 1, 3, 4, 5)]
  class(reordered) <- "zuarchive_limits"
  expect_error(archive_open(path, limits = reordered), class = "zuarchive_error_limit")
})

test_that("the refusals are checked in a fixed order: format, limits, x", {
  expect_error(archive_open(1, format = "rar", limits = 1), class = "zuarchive_error_format")
  expect_error(archive_open(1, limits = 1), class = "zuarchive_error_limit")
})

test_that("the condition helper builds the class vector of design section 6", {
  for (kind in c("format", "malformed", "encrypted", "limit", "path", "crc", "not_found")) {
    err <- tryCatch(zuarchive_abort(kind, "m", extra = 1), error = identity)
    expect_identical(
      class(err),
      c(paste0("zuarchive_error_", kind), "zuarchive_error", "error", "condition")
    )
    expect_identical(conditionMessage(err), "m")
    expect_identical(err$extra, 1)
  }
  err <- tryCatch(zuarchive_abort(NULL, "m"), error = identity)
  expect_identical(class(err), c("zuarchive_error", "error", "condition"))
  # An unknown kind is a bug in zuarchive, not a condition a caller can catch
  # as zuarchive_error.
  err <- tryCatch(zuarchive_abort("bogus", "m"), error = identity)
  expect_false(inherits(err, "zuarchive_error"))
})

test_that("every native error status maps to its condition", {
  codes <- zuarchive_codes()
  expect_error(abort_status(codes[["ZUAR_E_OPEN"]], "p"), class = "zuarchive_error_not_found")
  expect_error(abort_status(codes[["ZUAR_E_READ"]], "p"), class = "zuarchive_error_not_found")
  expect_error(abort_status(codes[["ZUAR_E_CHANGED"]], "p"), class = "zuarchive_error_format")
  err <- tryCatch(abort_status(codes[["ZUAR_E_CLOSED"]]), error = identity)
  expect_identical(class(err), c("zuarchive_error", "error", "condition"))
  # Out of memory is R's own error, no zuarchive_error.
  err <- tryCatch(abort_status(codes[["ZUAR_E_NOMEM"]]), error = identity)
  expect_false(inherits(err, "zuarchive_error"))
  # A status the R layer has no words for (the core's ZUAR_E_ARG, or a
  # code it does not know) is a bug, but still a zuarchive_error with no
  # subclass, so a caller's handler sees it (#52).
  for (status in c(codes[["ZUAR_E_ARG"]], codes[["ZUAR_E_BUSY"]], 999L)) {
    err <- tryCatch(abort_status(status), error = identity)
    expect_identical(class(err), c("zuarchive_error", "error", "condition"))
    expect_match(conditionMessage(err), "bug in zuarchive", fixed = TRUE)
  }
})

test_that("format codes and names round-trip through C's enum", {
  for (f in c("zip", "tar", "cfb")) {
    expect_identical(format_name(format_code(f)), f)
  }
  expect_identical(format_name(zuarchive_code("ZUAR_FORMAT_NONE")), NA_character_)
  expect_error(format_name(99L), "internal error")
  expect_identical(zuarchive_code("ZUAR_SNIFF_LEN"), 512L)
})

test_that("a handle prints its format and source", {
  expect_output(print(archive_open(fixture("zip-empty.zip"))), "<zuarchive_handle: zip, .*zip-empty.zip>")
  expect_output(print(archive_open(read_bytes(fixture("cfb-header.cfb")))), "<zuarchive_handle: cfb, 512 bytes in memory>")
})

test_that("a path outside the Windows code page opens, reads, writes and extracts", {
  # Design section 5 (2026-12-03): the core takes UTF-8 paths on Windows
  # and opens them with the wide functions, so a name no single code page
  # holds (Greek and CJK together) opens under R 4.1, whose native encoding
  # there is the code page. Elsewhere the native bytes reach the C library
  # unchanged. Such a name cannot be spelled in a locale that is not
  # UTF-8 on other systems, so the test needs one there.
  skip_if(
    .Platform$OS.type != "windows" && !isTRUE(l10n_info()[["UTF-8"]]),
    "a non-UTF-8 locale cannot name the file"
  )
  root <- withr::local_tempdir()
  dir <- file.path(root, "\u76ee\u5f55-\u65e5\u672c")
  dir.create(dir)
  path <- file.path(dir, "\u03a9mega-\u65e5\u672c.zip")
  expect_true(file.copy(fixture("zip-one.zip"), path))
  want <- archive_read(archive_open(read_bytes(fixture("zip-one.zip"))), "hello.txt")

  # The R reader, over a path handle, against the same bytes from memory.
  z <- archive_open(path)
  expect_identical(archive_format(z), "zip")
  expect_identical(archive_list(z)$name, "hello.txt")
  expect_identical(archive_read(z, "hello.txt"), want)
  # The C interface, through the registered table, which takes UTF-8.
  got <- capi(path, "hello.txt")
  expect_identical(got$status, "ZUAR_OK")
  expect_identical(got$bytes, want)

  # Written to such a path, and extracted under such a directory.
  out <- file.path(dir, "\u03a9-written-\u65e5\u672c.zip")
  src <- file.path(dir, "\u03a9-source.txt")
  writeBin(want, src)
  archive_write(out, src, names = "hello.txt")
  expect_identical(archive_read(archive_open(out), "hello.txt"), want)
  exdir <- file.path(dir, "\u03a9-out-\u65e5\u672c")
  archive_extract(archive_open(path), exdir)
  expect_identical(read_bytes(file.path(exdir, "hello.txt")), want)
})
