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
  expect_identical(
    handle_info(z)$size,
    as.double(file.size(fixture("zip-one.zip")))
  )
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
  # class attribute. From the registration table rather than
  # getNativeSymbolInfo(), which zukomp's R_forceSymbols() refuses by name.
  fake <- getDLLRegisteredRoutines("zukomp")$.Call$C_zuarchive_detect$address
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
  expect_identical(
    archive_format(archive_open(fixture("zip-empty.zip"))),
    "zip"
  )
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
  skip_if(
    under_valgrind(),
    "valgrind reports the forked child's copy of cli's thread"
  )
  path <- file.path(withr::local_tempdir(), "a.zip")
  file.copy(fixture("zip-one.zip"), path)
  for (z in list(archive_open(path), archive_open(read_bytes(path)))) {
    job <- parallel::mcparallel(list(
      archive_format(z),
      archive_read(z, "hello.txt")
    ))
    child <- parallel::mccollect(job, wait = TRUE)[[1]]
    expect_identical(child, list("zip", charToRaw("zuarchive fixture\n")))
    expect_identical(archive_format(z), "zip")
    expect_identical(
      archive_read(z, "hello.txt"),
      charToRaw("zuarchive fixture\n")
    )
  }
})

test_that("a refused open leaves nothing behind and the next open works", {
  # The unwind guard itself is structural (src/zuarchive.c: the pointer and
  # its finalizer exist before the C handle, and no R allocation happens
  # while a FILE* is open); valgrind's leak check in native-checks.yaml is
  # what sees a leak. This is the sequence seen from R.
  expect_error(
    archive_open(fixture("random.bin")),
    class = "zuarchive_error_format"
  )
  gc(full = TRUE)
  expect_identical(archive_format(archive_open(fixture("zip-one.zip"))), "zip")
})

# ---- archive_stream() as a sequence (roadmap Stage 2) ---------------------
#
# A stream is not an object the caller holds, but it is a sequence over a
# handle the caller can interleave with: the callback runs R code between
# chunks, so it can fail, release the handle, read it again, or force a
# collection. Every reader opens and closes the archive within its call
# (src/zuarchive.c, R_UnwindProtect), so after any of these the handle reads
# as before.

test_that("a callback that errors on chunk 2, then a fresh read gives the whole member", {
  fx <- stream_member()
  path <- withr::local_tempfile(fileext = ".zip")
  writeBin(fx$bytes, path)
  for (z in list(archive_open(fx$bytes), archive_open(path))) {
    received <- list()
    err <- expect_error(
      archive_stream(
        z,
        "m.bin",
        function(chunk) {
          received[[length(received) + 1L]] <<- chunk
          if (length(received) == 2L) {
            stop(structure(
              class = c("stop_here", "error", "condition"),
              list(message = "chunk 2", call = NULL)
            ))
          }
        },
        chunk_size = 1000
      ),
      class = "stop_here"
    )
    # The callback's own condition, passed on as it is.
    expect_false(inherits(err, "zuarchive_error"))
    # It saw chunks 1 and 2, the member's first 2000 bytes, and nothing more.
    expect_identical(do.call(c, received), fx$data[1:2000])
    # A fresh read and a fresh stream give the whole member.
    expect_identical(archive_read(z, "m.bin"), fx$data)
    again <- raw(0)
    expect_identical(
      archive_stream(z, "m.bin", function(chunk) again <<- c(again, chunk)),
      as.double(length(fx$data))
    )
    expect_identical(again, fx$data)
  }
  gc(full = TRUE)
})

test_that("a callback that releases the handle finishes the stream; the next use is refused", {
  fx <- stream_member()
  z <- archive_open(fx$bytes)
  got <- raw(0)
  n <- archive_stream(
    z,
    "m.bin",
    function(chunk) {
      got <<- c(got, chunk)
      if (length(got) == 1000L) {
        handle_release(z)
        # Nothing but this call's own protection now keeps the vector alive.
        gc(full = TRUE)
      }
    },
    chunk_size = 1000
  )
  expect_identical(got, fx$data)
  expect_identical(n, as.double(length(fx$data)))
  expect_error(archive_read(z, "m.bin"), class = "zuarchive_error")
  expect_error(
    archive_stream(z, "m.bin", function(x) NULL),
    class = "zuarchive_error"
  )
})

test_that("a path handle's file deleted mid-stream: the stream finishes, the next use is not found", {
  # Deleting an open file is refused on Windows.
  skip_on_os("windows")
  fx <- stream_member()
  path <- withr::local_tempfile(fileext = ".zip")
  writeBin(fx$bytes, path)
  z <- archive_open(path)
  got <- raw(0)
  archive_stream(
    z,
    "m.bin",
    function(chunk) {
      got <<- c(got, chunk)
      if (file.exists(path)) unlink(path)
    },
    chunk_size = 500
  )
  expect_identical(got, fx$data)
  expect_error(archive_list(z), class = "zuarchive_error_not_found")
})

test_that("a callback may read the same handle, and collect garbage, mid-stream", {
  fx <- stream_member()
  for (z in list(archive_open(fx$bytes))) {
    inner <- list()
    got <- raw(0)
    archive_stream(
      z,
      "m.bin",
      function(chunk) {
        got <<- c(got, chunk)
        inner[[length(inner) + 1L]] <<- archive_read(z, "s.txt")
        archive_stream(z, "s.txt", function(x) NULL)
        gc()
      },
      chunk_size = 4096
    )
    expect_identical(got, fx$data)
    expect_true(all(vapply(inner, identical, TRUE, charToRaw("small"))))
  }
})

test_that("a stream on a restored or released handle is refused before the callback runs", {
  fx <- stream_member()
  restored <- unserialize(serialize(archive_open(fx$bytes), NULL))
  called <- FALSE
  expect_error(
    archive_stream(restored, "m.bin", function(x) called <<- TRUE),
    class = "zuarchive_error"
  )
  expect_error(archive_list(restored), class = "zuarchive_error")
  expect_error(archive_read(restored, "m.bin"), class = "zuarchive_error")
  expect_false(called)
})

test_that("many failed and interrupted streams leave the handle reading", {
  fx <- stream_member()
  z <- archive_open(fx$bytes)
  for (i in 1:50) {
    try(
      archive_stream(z, "m.bin", function(chunk) stop("no"), chunk_size = 1),
      silent = TRUE
    )
  }
  gc(full = TRUE)
  expect_identical(archive_read(z, "m.bin"), fx$data)
})
