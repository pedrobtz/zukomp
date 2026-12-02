# The archive handle (design section 4) as an object that outlives the call
# that made it: its out-of-order sequences, and the owner, fork and unwind
# guards .agents/assurance.md records in the Objects row.

test_that("a raw handle keeps its bytes alive after every R reference is gone", {
  # The only reference to the vector is the one the handle holds: it is made
  # inside the function and dropped when the function returns.
  open_fresh <- function() {
    bytes <- read_bytes(fixture("zip-one.zip"))
    archive_open(bytes)
  }
  z <- open_fresh()
  gc(full = TRUE)
  gc(full = TRUE)
  expect_identical(archive_format(z), "zip")
  expect_identical(handle_info(z)$size, as.double(file.size(fixture("zip-one.zip"))))
})

test_that("changing the caller's vector after open does not change the handle", {
  bytes <- read_bytes(fixture("zip-one.zip"))
  z <- archive_open(bytes)
  bytes[1:4] <- as.raw(0)
  expect_identical(archive_format(bytes), NA_character_)
  expect_identical(archive_format(z), "zip")
})

test_that("a serialised and restored handle raises zuarchive_error", {
  for (z in list(
    archive_open(read_bytes(fixture("zip-one.zip"))),
    archive_open(fixture("tar-ustar.tar"))
  )) {
    restored <- unserialize(serialize(z, NULL))
    expect_s3_class(restored, "zuarchive_handle")
    expect_null(handle_info(restored))
    err <- expect_error(archive_format(restored), class = "zuarchive_error")
    expect_identical(class(err), c("zuarchive_error", "error", "condition"))
    expect_output(print(restored), "not open")
    # The original is untouched.
    expect_false(is.na(archive_format(z)))
  }
  path <- withr::local_tempfile(fileext = ".rds")
  saveRDS(archive_open(fixture("zip-one.zip")), path)
  expect_error(archive_format(readRDS(path)), class = "zuarchive_error")
})

test_that("a pointer that is not a zuarchive handle is never dereferenced", {
  # A crafted object: the right class on a foreign, non-NULL external
  # pointer (a native symbol's address, made afresh by each call, so
  # classing it touches nothing shared). C checks the pointer's tag, not the
  # class attribute.
  fake <- getNativeSymbolInfo("zuarchive_detect", PACKAGE = "zuarchive")$address
  expect_identical(typeof(fake), "externalptr")
  class(fake) <- "zuarchive_handle"
  expect_null(handle_info(fake))
  expect_error(archive_format(fake), class = "zuarchive_error")
  expect_false(handle_release(fake))
})

test_that("release then use raises zuarchive_error; a second release is a no-op", {
  z <- archive_open(read_bytes(fixture("zip-one.zip")))
  expect_true(handle_release(z))
  expect_error(archive_format(z), class = "zuarchive_error")
  # The finalizer has already run once: running it again, and letting gc()
  # run it a third time, must find nothing to free.
  expect_false(handle_release(z))
  rm(z)
  gc(full = TRUE)
  gc(full = TRUE)
  expect_true(TRUE)
})

test_that("a released raw handle lets go of its bytes", {
  z <- archive_open(read_bytes(fixture("zip-one.zip")))
  handle_release(z)
  expect_null(handle_info(z))
})

test_that("many handles are finalised by gc() without error", {
  for (i in 1:200) {
    archive_open(read_bytes(fixture("zip-empty.zip")))
    archive_open(fixture("cfb-header.cfb"))
  }
  gc(full = TRUE)
  expect_identical(archive_format(archive_open(fixture("zip-empty.zip"))), "zip")
})

test_that("a path handle sees its file replaced by the same format", {
  path <- file.path(withr::local_tempdir(), "a.zip")
  file.copy(fixture("zip-one.zip"), path)
  z <- archive_open(path)
  file.copy(fixture("zip-empty.zip"), path, overwrite = TRUE)
  expect_identical(archive_format(z), "zip")
})

test_that("a path handle refuses its file replaced by another format", {
  path <- file.path(withr::local_tempdir(), "a.zip")
  file.copy(fixture("zip-one.zip"), path)
  z <- archive_open(path)
  file.copy(fixture("tar-ustar.tar"), path, overwrite = TRUE)
  err <- expect_error(archive_format(z), class = "zuarchive_error_format")
  expect_identical(normalizePath(err$path), normalizePath(path))
  # Put back, the handle works again: it holds no state from the failure.
  file.copy(fixture("zip-one.zip"), path, overwrite = TRUE)
  expect_identical(archive_format(z), "zip")
})

test_that("a path handle whose file is deleted raises zuarchive_error_not_found", {
  path <- file.path(withr::local_tempdir(), "a.tar")
  file.copy(fixture("tar-gnu.tar"), path)
  z <- archive_open(path)
  unlink(path)
  expect_error(archive_format(z), class = "zuarchive_error_not_found")
  file.copy(fixture("tar-gnu.tar"), path)
  expect_identical(archive_format(z), "tar")
})

test_that("a path handle whose file is emptied raises zuarchive_error_format", {
  path <- file.path(withr::local_tempdir(), "a.cfb")
  file.copy(fixture("cfb-header.cfb"), path)
  z <- archive_open(path)
  writeBin(raw(), path)
  expect_error(archive_format(z), class = "zuarchive_error_format")
})

test_that("a handle opened with a forced format stays valid while the bytes stay unmarked", {
  path <- file.path(withr::local_tempdir(), "old.tar")
  writeBin(raw(1024), path)
  z <- archive_open(path, format = "tar")
  expect_identical(archive_format(z), "tar")
  # Gaining a magic number of its own is a change of format.
  file.copy(fixture("zip-one.zip"), path, overwrite = TRUE)
  expect_error(archive_format(z), class = "zuarchive_error_format")
})

test_that("a path handle survives a change of working directory", {
  dir <- withr::local_tempdir()
  file.copy(fixture("zip-one.zip"), file.path(dir, "a.zip"))
  z <- withr::with_dir(dir, archive_open("a.zip"))
  withr::local_dir(tempdir())
  expect_identical(archive_format(z), "zip")
})

test_that("a forked child uses the handle and the parent still can", {
  # The fork guard: a handle holds no descriptor, lock or PID between calls,
  # so a child gets a private copy of plain memory. Forking is Unix only.
  skip_on_os("windows")
  # Valgrind follows the child and reports, at its exit, the stack of a
  # thread cli started in the parent (testthat's reporter) as possibly
  # lost: the child exits through mcexit() without the thread it inherited
  # the memory of. Not zuarchive's memory, and this test runs on every
  # other Unix leg.
  skip_if(under_valgrind(), "valgrind reports the forked child's copy of cli's thread")
  path <- file.path(withr::local_tempdir(), "a.zip")
  file.copy(fixture("zip-one.zip"), path)
  for (z in list(archive_open(path), archive_open(read_bytes(path)))) {
    job <- parallel::mcparallel(archive_format(z))
    child <- parallel::mccollect(job, wait = TRUE)[[1]]
    expect_identical(child, "zip")
    expect_identical(archive_format(z), "zip")
  }
})

test_that("a refused open leaves nothing behind and the next open works", {
  # The unwind guard itself is structural (src/zuarchive.c: the pointer and
  # its finalizer exist before the C handle, and no R allocation happens
  # while a FILE* is open); valgrind's leak check in native-checks.yaml is
  # what sees a leak. This is the sequence seen from R.
  expect_error(archive_open(fixture("random.bin")), class = "zuarchive_error_format")
  gc(full = TRUE)
  expect_identical(archive_format(archive_open(fixture("zip-one.zip"))), "zip")
})
