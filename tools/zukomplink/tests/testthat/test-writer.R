# The ZIP writer in the linked archive (#174): mz_zip_writer_*, compiled into
# libzukomp.a for zuarchive. Every assertion compares the writer's output
# with something other than the writer: miniz's reader for the round trip,
# an R CRC-32 and R's own UTC calendar for the fields, and, outside this
# file, Python's zipfile and unzip(1) (tools/check-linking.sh).

each_writer <- function() {
  expand.grid(sink = c("heap", "callback"), add = c("mem", "read_callback"),
              stringsAsFactors = FALSE)
}

test_that("the R CRC-32 the round trip relies on is CRC-32", {
  # The check value from the CRC catalogue, and the empty input.
  expect_identical(crc32_r(charToRaw("123456789")), 3421780262)  # 0xCBF43926
  expect_identical(crc32_r(raw(0)), 0)
})

test_that("each writer round-trips through the reader", {
  ways <- each_writer()
  for (k in seq_len(nrow(ways))) {
    w <- ways[k, ]
    info <- paste(w$sink, w$add)
    zip <- zip_write(writer_names(), writer_data(), writer_mtime(),
                     sink = w$sink, add = w$add)
    back <- zip_read_mem(zip)
    expect_identical(back$name, writer_names(), info = info)
    expect_identical(back$data, writer_data(), info = info)
    expect_identical(back$crc32,
                     vapply(writer_data(), crc32_r, numeric(1)), info = info)
    # Deflated where it pays at level 6; the reader takes 0 and 8 alike.
    expect_identical(back$method[2], 8L, info = info)
  }
})

test_that("level 0 stores, and the stored archive round-trips", {
  zip <- zip_write(writer_names(), writer_data(), writer_mtime(), level = 0L)
  back <- zip_read_mem(zip)
  expect_identical(back$method, rep(0L, length(writer_names())))
  expect_identical(back$data, writer_data())
})

test_that("the heap and the write callback produce the same bytes", {
  for (add in c("mem", "read_callback")) {
    expect_identical(
      zip_write(writer_names(), writer_data(), writer_mtime(),
                sink = "heap", add = add),
      zip_write(writer_names(), writer_data(), writer_mtime(),
                sink = "callback", add = add),
      info = add)
  }
})

test_that("the same members and times give the same bytes twice", {
  # Two seconds and a little apart, so the clock has crossed at least one
  # DOS tick between the two: a writer that read it for the member given no
  # time would differ here.
  ways <- each_writer()
  one <- lapply(seq_len(nrow(ways)), function(k) {
    zip_write(writer_names(), writer_data(), writer_mtime(),
              sink = ways$sink[k], add = ways$add[k])
  })
  Sys.sleep(2.1)
  for (k in seq_len(nrow(ways))) {
    two <- zip_write(writer_names(), writer_data(), writer_mtime(),
                     sink = ways$sink[k], add = ways$add[k])
    expect_identical(two, one[[k]], info = paste(ways$sink[k], ways$add[k]))
  }
})

test_that("a given time is stored as its UTC fields, in both headers", {
  for (add in c("mem", "read_callback")) {
    zip <- zip_write(writer_names(), writer_data(), writer_mtime(), add = add)
    got <- dos_fields_in(zip)
    expect_identical(got$name, writer_names())
    want <- vapply(writer_mtime(), dos_fields, integer(2))
    expect_identical(got$cd_time, unname(want["time", ]), info = add)
    expect_identical(got$cd_date, unname(want["date", ]), info = add)
    expect_identical(got$lh_time, got$cd_time, info = add)
    expect_identical(got$lh_date, got$cd_date, info = add)
  }
})

test_that("no time given stores zero fields rather than the clock", {
  # Upstream reads time() here. With MINIZ_NO_CLOCK (patch 0007) the archive
  # writes the zeros MINIZ_NO_TIME writes, so the bytes cannot depend on
  # when they were written.
  for (add in c("mem", "read_callback")) {
    zip <- zip_write("a.txt", list(charToRaw("a")), NA_real_, add = add)
    got <- dos_fields_in(zip)
    expect_identical(c(got$cd_time, got$cd_date, got$lh_time, got$lh_date),
                     c(0L, 0L, 0L, 0L), info = add)
  }
})

test_that("the bytes do not depend on the time zone", {
  # Upstream converts through localtime(). Zones a whole day apart, and one
  # with a 45-minute offset, so no rounding can hide a difference.
  zones <- c("UTC", "Pacific/Kiritimati", "Pacific/Pago_Pago",
             "Pacific/Chatham")
  written <- lapply(zones, function(tz) {
    withr::local_timezone(tz)
    zip_write(writer_names(), writer_data(), writer_mtime())
  })
  for (k in seq_along(zones)[-1]) {
    expect_identical(written[[k]], written[[1]], info = zones[k])
  }
})

test_that("times outside the DOS range are clamped, either side", {
  # The range is a limit: one second either side of each end, and the ends.
  lo <- dos_lo()
  hi <- dos_hi()
  ts <- c(-86400, 0, lo - 1, lo, lo + 1, hi - 1, hi, hi + 1, hi + 2,
          hi + 86400 * 400)
  zip <- zip_write(paste0("m", seq_along(ts)),
                   rep(list(charToRaw("x")), length(ts)), ts)
  got <- dos_fields_in(zip)
  want <- vapply(ts, dos_fields, integer(2))
  expect_identical(got$cd_time, unname(want["time", ]))
  expect_identical(got$cd_date, unname(want["date", ]))
  # And concretely: the low end is 1980-01-01 00:00:00, the high end
  # 2107-12-31 23:59:58, so the clamp is not just agreeing with itself.
  expect_identical(c(got$cd_time[1], got$cd_date[1]), c(0L, 33L))
  expect_identical(c(got$cd_time[8], got$cd_date[8]),
                   c(23L * 2048L + 59L * 32L + 29L,
                     127L * 512L + 12L * 32L + 31L))
})

test_that("the reader gives back the written time, in UTC", {
  # m_time comes from mz_zip_reader_file_stat(), which converts the fields
  # with mktime() in local time: equal to the written time only when local
  # time is UTC, and then to the second below it, as the fields are halved.
  # Not on Windows, where R's TZ does not reach the C runtime's mktime().
  skip_on_os("windows")
  withr::local_timezone("UTC")
  zip <- zip_write(writer_names(), writer_data(), writer_mtime())
  t <- writer_mtime()
  have <- !is.na(t)
  expect_identical(zip_read_mem(zip)$mtime[have], t[have] - t[have] %% 2)
})

test_that("the bytes are the ones committed, on every platform", {
  # written.zip was made by this writer on one machine; every other CI leg
  # must make the same bytes. If a miniz update changes them on purpose,
  # regenerate with
  #   writeBin(zukomplink::zip_write(<writer_names() etc.>),
  #            "tools/zukomplink/inst/extdata/written.zip")
  # and say so in NEWS.md: zuarchive promises identical bytes.
  path <- system.file("extdata", "written.zip", package = "zukomplink")
  skip_if(!nzchar(path), "written.zip is not installed")
  want <- readBin(path, "raw", file.size(path))
  expect_identical(zip_write(writer_names(), writer_data(), writer_mtime()),
                   want)
})

test_that("a refused member is an error, not a short archive", {
  # miniz refuses an absolute name (APPNOTE 4.4.17): the writer's error path.
  expect_error(zip_write("/abs.txt", list(charToRaw("x")), 0),
               class = "zukomplink_error")
})
