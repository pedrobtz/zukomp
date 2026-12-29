# The test builder (helper-zipbuild.R) checked against the zip package and
# against published CRC-32 check values, so that an archive a test builds is
# the archive the test means.

test_that("crc32_bytes() gives the published check values", {
  # The CRC-32 check value (the catalogue's "check": CRC of "123456789").
  expect_identical(crc32_bytes(charToRaw("123456789")), 0xCBF43926)
  expect_identical(crc32_bytes(raw(0)), 0)
  expect_identical(crc32_bytes(charToRaw("a")), 0xE8B7BE43)
  expect_identical(
    crc32_bytes(charToRaw("The quick brown fox jumps over the lazy dog")),
    0x414FA339
  )
  # Bit 31 set in the result, the value R's integers cannot hold.
  expect_gt(crc32_bytes(charToRaw("123456789")), 2^31)
})

test_that("le16() and le32() write little-endian fields", {
  expect_identical(le16(0x1234), as.raw(c(0x34, 0x12)))
  expect_identical(le32(0x04034b50), as.raw(c(0x50, 0x4b, 0x03, 0x04)))
  expect_identical(le32(0xFFFFFFFF), as.raw(rep(0xff, 4)))
})

test_that("a built archive reads back through the zip package", {
  skip_if_not_installed("zip")
  withr::local_timezone("America/New_York")
  data <- list(
    "a.txt" = charToRaw("hello"),
    "dir/b.bin" = as.raw(rep(0:255, 20)),
    "empty" = raw(0)
  )
  bytes <- zip_build(list(
    zip_member("a.txt", data[["a.txt"]]),
    zip_member("dir/b.bin", data[["dir/b.bin"]], "deflate"),
    zip_member("empty", raw(0), "deflate")
  ))
  path <- withr::local_tempfile(fileext = ".zip")
  writeBin(bytes, path)
  l <- zip::zip_list(path)
  expect_identical(l$filename, names(data))
  expect_identical(as.double(l$uncompressed_size), c(5, 5120, 0))
  expect_identical(
    as.double(unclass(l$crc32)) %% 2^32,
    unname(vapply(data, crc32_bytes, 0))
  )
  out <- withr::local_tempdir()
  zip::unzip(path, exdir = out)
  for (n in names(data)) {
    expect_identical(read_bytes(file.path(out, n)), data[[n]], info = n)
  }
  # The DOS date the builder writes: 2026-12-02 00:00, a wall-clock time.
  # The zip package reads it in the session's zone on Unix and as UTC on
  # Windows, so either instant is accepted.
  stamp <- format(l$timestamp[1], "%Y-%m-%d %H:%M", tz = "")
  utc <- format(l$timestamp[1], "%Y-%m-%d %H:%M", tz = "UTC")
  expect_true("2026-12-02 00:00" %in% c(stamp, utc), info = paste(stamp, utc))
})

test_that("zip_payload_at() points at the member's first payload byte", {
  ms <- list(
    zip_member("a", charToRaw("AAAA")),
    zip_member("bb", charToRaw("BBB"))
  )
  bytes <- zip_build(ms)
  expect_identical(bytes[zip_payload_at(ms, 1) + 0:3], charToRaw("AAAA"))
  expect_identical(bytes[zip_payload_at(ms, 2) + 0:2], charToRaw("BBB"))
})
