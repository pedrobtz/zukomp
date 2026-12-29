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

test_that("zip_payload_at() points at the member's first payload byte", {
  ms <- list(
    zip_member("a", charToRaw("AAAA")),
    zip_member("bb", charToRaw("BBB"))
  )
  bytes <- zip_build(ms)
  expect_identical(bytes[zip_payload_at(ms, 1) + 0:3], charToRaw("AAAA"))
  expect_identical(bytes[zip_payload_at(ms, 2) + 0:2], charToRaw("BBB"))
})
