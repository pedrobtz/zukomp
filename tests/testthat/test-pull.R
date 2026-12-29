# The pull reader of the C interface (zuar_archive_member_open(),
# zuar_member_read(), zuar_member_close(); roadmap Stage 8, design section
# 5), through the table R_GetCCallable() resolves (helper-capi.R, mode
# "pull"). The oracles are archive_read(), for the bytes and the refusal,
# and zuar_archive_stream() at the same chunk, for what a caller received
# before a refusal. Its lifecycle and refusals of arguments are
# ctest/test_capi.c's, with no R.

test_that("pulling every member in any piece size gives archive_read()'s bytes or its refusal", {
  files <- capi_fixtures()
  checked <- 0L
  for (f in files) {
    z <- tryCatch(archive_open(f), error = function(e) NULL)
    lst <- if (is.null(z)) NULL else tryCatch(archive_list(z), error = function(e) NULL)
    if (is.null(lst)) {
      next
    }
    fmt <- archive_format(z)
    if (is.na(fmt)) fmt <- "zip"
    bytes <- read_bytes(f)
    # One expectation per fixture, over a record per member and piece size:
    # the same comparisons, without testthat's per-expectation cost, which
    # was most of the suite's time under valgrind (#12).
    got_f <- want_f <- list()
    for (name in unique(lst$name[nzchar(lst$name)])) {
      want <- r_read(z, name)
      size <- if (is.character(want)) 1 else length(want)
      for (chunk in pull_chunks(size)) {
        key <- paste(name, chunk)
        got <- capi(bytes, name, mode = "pull", chunk = chunk)
        if (is.character(want)) {
          got_f[[key]] <- capi_class(got$status, fmt)
          want_f[[key]] <- want
          next
        }
        # Every piece but the last is exactly the size asked for.
        got_f[[key]] <- got[c("status", "bytes", "chunks", "ragged")]
        want_f[[key]] <- list(
          status = "ZUAR_OK", bytes = want,
          chunks = as.double(ceiling(length(want) / chunk)), ragged = FALSE
        )
      }
      checked <- checked + 1L
    }
    expect_identical(got_f, want_f, info = f)
  }
  expect_gt(checked, 200L)
})

test_that("a refused member hands over by pulling what a stream hands over", {
  # The members archive_read() refuses after reading some of them: a bad
  # CRC-32 (every byte, then the refusal), a DEFLATE stream cut short and a
  # zstd payload that is no frame (the whole pieces before the damage).
  cases <- list(
    list(fixture("hostile/bad-crc.zip"), "a.txt", "ZUAR_E_CRC"),
    list(fixture("hostile/truncated-deflate.zip"), "cut.txt",
         "ZUAR_E_MALFORMED"),
    list(fixture("hostile/zstd.zip"), NULL, NULL)
  )
  zs <- archive_list(archive_open(fixture("hostile/zstd.zip")))$name[[1L]]
  cases[[3]][[2]] <- zs
  cases[[3]][[3]] <- capi(read_bytes(fixture("hostile/zstd.zip")), zs)$status
  for (case in cases) {
    bytes <- read_bytes(case[[1]])
    for (chunk in c(1, 7, 100, 4096)) {
      info <- c(case[[1]], chunk)
      pulled <- capi(bytes, case[[2]], mode = "pull", chunk = chunk)
      pushed <- capi(bytes, case[[2]], mode = "stream", chunk = chunk)
      expect_identical(pulled$status, case[[3]], info = info)
      expect_identical(pushed$status, case[[3]], info = info)
      expect_identical(pulled$bytes, pushed$bytes, info = info)
      expect_identical(pulled$delivered, pushed$delivered, info = info)
    }
  }
  # A CRC-32 that fails is known only after the last byte: all of them
  # were handed over.
  crc <- capi(read_bytes(fixture("hostile/bad-crc.zip")), "a.txt",
              mode = "pull", chunk = 7)
  expect_identical(length(crc$bytes), 26L)
  # A DEFLATE stream cut short gives its good bytes first, a piece at a
  # time: byte by byte, some.
  cut <- capi(read_bytes(fixture("hostile/truncated-deflate.zip")), "cut.txt",
              mode = "pull", chunk = 1)
  expect_gt(length(cut$bytes), 0L)
})

test_that("a DEFLATE member larger than the decoder's window pulls whole in every piece size", {
  # tinfl's ring is 32 KiB: the pieces cross it many times, and in pieces
  # that do not divide it. The oracle is the bytes written.
  withr::local_seed(8)
  words <- c("alpha", "beta", "gamma", "delta", "\n", "epsilon")
  text <- charToRaw(paste(sample(words, 60000, replace = TRUE), collapse = " "))
  noise <- as.raw(sample.int(256, 70000, replace = TRUE) - 1L)
  dir <- withr::local_tempdir()
  files <- file.path(dir, c("text.txt", "noise.bin"))
  writeBin(text, files[[1]])
  writeBin(noise, files[[2]])
  path <- file.path(dir, "big.zip")
  archive_write(path, files)
  expect_identical(archive_list(archive_open(path))$method,
                   c("deflate", "deflate"))
  bytes <- read_bytes(path)
  for (chunk in c(1, 7, 4096, 32768, 32769, 65536, 1e6)) {
    got <- capi(bytes, "text.txt", mode = "pull", chunk = chunk)
    expect_identical(got$status, "ZUAR_OK", info = chunk)
    expect_identical(got$bytes, text, info = chunk)
    expect_false(got$ragged, info = chunk)
    got <- capi(bytes, "noise.bin", mode = "pull", chunk = chunk)
    expect_identical(got$bytes, noise, info = chunk)
    expect_false(got$ragged, info = chunk)
  }
})

test_that("max_ratio binds the pull reader at limit - 1, limit and limit + 1", {
  # zip-one.zip's member, stored: ratio 1. A DEFLATE member's own ratio,
  # from what archive_list() says, bounds it from either side.
  dir <- withr::local_tempdir()
  src <- file.path(dir, "zeros.bin")
  writeBin(raw(10000), src)
  path <- file.path(dir, "z.zip")
  archive_write(path, src)
  lst <- archive_list(archive_open(path))
  ratio <- lst$size / lst$compressed
  bytes <- read_bytes(path)
  at <- function(r) {
    capi(bytes, "zeros.bin", mode = "pull", chunk = 4096,
         limits = archive_limits(max_ratio = r))$status
  }
  expect_identical(at(ratio - 1), "ZUAR_E_LIMIT_RATIO")
  expect_identical(at(ratio), "ZUAR_OK")
  expect_identical(at(ratio + 1), "ZUAR_OK")
})

test_that("max_total binds an archive whose members are pulled", {
  bytes <- read_bytes(fixture("codecs/zstd.zip"))
  total <- sum(archive_list(archive_open(bytes))$size)
  at <- function(n) {
    capi(bytes, "text.txt", mode = "pull", chunk = 4096,
         limits = archive_limits(max_total = n))$status
  }
  expect_identical(at(total - 1), "ZUAR_E_LIMIT_TOTAL")
  expect_identical(at(total), "ZUAR_OK")
  expect_identical(at(total + 1), "ZUAR_OK")
})

test_that("a refused member hands over the same bytes however it is chunked", {
  # Design section 5's chunking rule, which the fuzz oracle holds too: a
  # fixed chunking stops a member that fails part-way at its last whole
  # piece, short of the unchunked bytes by less than a piece, and pulling
  # at a piece size hands over what streaming at that chunk does. The
  # zstd case (fuzz/zstd-cut-*.zip, found by tools/fuzz/zip.c on #36)
  # once handed over more in pieces of 7 than unchunked.
  checked <- 0L
  for (f in capi_fixtures()) {
    z <- tryCatch(archive_open(f), error = function(e) NULL)
    lst <- if (is.null(z)) NULL else tryCatch(archive_list(z), error = function(e) NULL)
    if (is.null(lst) || !identical(archive_format(z), "zip")) {
      next
    }
    bytes <- read_bytes(f)
    for (name in unique(lst$name[nzchar(lst$name)])) {
      if (!is.character(r_read(z, name))) {
        next
      }
      whole <- capi(bytes, name, mode = "stream", chunk = 0)
      if (identical(whole$status, "ZUAR_E_CRC")) {
        next
      }
      got_m <- want_m <- list()
      for (chunk in c(1, 7, 100)) {
        key <- as.character(chunk)
        streamed <- capi(bytes, name, mode = "stream", chunk = chunk)
        pulled <- capi(bytes, name, mode = "pull", chunk = chunk)
        n <- length(streamed$bytes)
        got_m[[key]] <- list(
          streamed_status = streamed$status,
          not_past_whole = n <= length(whole$bytes),
          short_by_less_than_a_piece = length(whole$bytes) - n < chunk,
          whole_pieces = n %% chunk,
          streamed_bytes = streamed$bytes,
          pulled_status = pulled$status,
          pulled_bytes = pulled$bytes
        )
        want_m[[key]] <- list(
          streamed_status = whole$status,
          not_past_whole = TRUE,
          short_by_less_than_a_piece = TRUE,
          whole_pieces = 0,
          streamed_bytes = whole$bytes[seq_len(n)],
          pulled_status = whole$status,
          pulled_bytes = streamed$bytes
        )
      }
      expect_identical(got_m, want_m, info = c(basename(f), name))
      checked <- checked + 1L
    }
  }
  expect_gt(checked, 5L)
})

test_that("the probe's ragged detector fires on a short piece before the last (#60)", {
  # pull_short asks zuar_member_read() for chunk - 1 bytes the second
  # time: a short middle piece, which `ragged` must report. The bytes are
  # still whole, and a short last piece alone is not ragged.
  want <- as.raw(seq_len(100) %% 256)
  bytes <- zip_of(list("m.bin" = want))
  short <- capi(bytes, "m.bin", mode = "pull_short", chunk = 7)
  expect_identical(short$status, "ZUAR_OK")
  expect_identical(short$bytes, want)
  expect_true(short$ragged)
  full <- capi(bytes, "m.bin", mode = "pull", chunk = 7)
  expect_identical(full$bytes, want)
  expect_false(full$ragged)
  # 13 bytes in pieces of 7 then 6: the short piece is the last.
  two <- zip_of(list("m.bin" = want[1:13]))
  expect_false(capi(two, "m.bin", mode = "pull_short", chunk = 7)$ragged)
  expect_identical(capi(two, "m.bin", mode = "pull_short", chunk = 7)$chunks, 2)
})
