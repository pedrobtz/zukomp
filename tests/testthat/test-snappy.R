# Snappy, as two codecs (#173, design 22 decision 35): snappy-raw, the block
# of Google's format_description.txt, and snappy-frame, its
# framing_format.txt. The oracles are Google's own test vectors (the
# hand-built ones from snappy_unittest.cc, spelled out below, and the
# baddata files under fixtures/snappy-google/), streams python-snappy wrote
# (fixtures/snappy-raw/ and snappy-frame/, decoded here and in
# test-acceptance.R's criterion 3), and round trips. The limits are
# straddled for every codec, these two included, in test-limit-edges.R.

# -- Google's vectors ---------------------------------------------------------

test_that("snappy-raw passes Google's hand-built vectors", {
  # From snappy_unittest.cc at google/snappy 1.2.2, test by test.
  # ReadPastEndOfBuffer: a block that ends on a one-byte literal.
  expect_identical(komp_decompress(as.raw(c(0x01, 0x00, 0x78)), "snappy-raw"),
                   charToRaw("x"))
  # SnappyCorruption.TruncatedVarint: the length's only byte says more
  # follow. A length cut short is the field arriving short (design 7).
  expect_codec_error(komp_decompress(as.raw(0xf0), "snappy-raw"),
                     "zukomp_truncated")
  # UnterminatedVarint: five continuation bytes, then a sixth.
  expect_codec_error(
    komp_decompress(as.raw(c(0x80, 0x80, 0x80, 0x80, 0x80, 0x0a)),
                    "snappy-raw"),
    "zukomp_invalid_data")
  # OverflowingVarint: a fifth byte past the 32 bits the length has.
  expect_codec_error(
    komp_decompress(as.raw(c(0xfb, 0xff, 0xff, 0xff, 0x7f)), "snappy-raw"),
    "zukomp_invalid_data")
  # ZeroOffsetCopy and ZeroOffsetCopyValidation: a copy with offset 0.
  for (z in list(as.raw(c(0x40, 0x12, 0x00, 0x00)),
                 as.raw(c(0x05, 0x12, 0x00, 0x00)))) {
    expect_codec_error(komp_decompress(z, "snappy-raw"), "zukomp_invalid_data")
  }
})

test_that("snappy-raw decodes Google's four-byte-offset copy", {
  # Snappy.FourByteOffset: no compressor emits a copy with a 4-byte offset,
  # since they all work in 64 KiB fragments, so upstream builds one by hand:
  # one fragment, then the other repeated to past 64 KiB, then a copy of the
  # first from 100029 bytes back.
  f1 <- charToRaw("012345689abcdefghijklmnopqrstuvwxyz")
  f2 <- charToRaw("some other string")
  n2 <- 100000L %/% length(f2)
  src <- c(f1, rep(f2, n2), f1)
  offset <- length(f1) + n2 * length(f2)
  expect_gt(offset, 65535L)
  copy4 <- c(as.raw(3L + (length(f1) - 1L) * 4L),
             as.raw(c(offset %% 256L, (offset %/% 256L) %% 256L,
                      (offset %/% 65536L) %% 256L, 0L)))
  z <- c(snappy_varint(length(src)), snappy_literal(f1),
         do.call(c, rep(list(snappy_literal(f2)), n2)), copy4)
  expect_identical(komp_decompress(z, "snappy-raw"), src)
  expect_identical(zu_test_stream(z, "snappy-raw", "decode", in_chunk = 1L,
                                  out_chunk = 1L), src)
})

test_that("snappy-raw rejects Google's corrupted blocks", {
  # CorruptedTest.VerifyCorrupted. Its own blocks come from upstream's
  # compressor; the same lies are told here about this build's block.
  src <- charToRaw("making sure we don't crash with corrupted input")
  z <- komp_compress(src, "snappy-raw")
  z[2] <- as.raw(as.integer(z[2]) - 1L)
  z[4] <- as.raw((as.integer(z[4]) + 1L) %% 256L)
  expect_error(komp_decompress(z, "snappy-raw"), class = "zukomp_error")
  # A block that decodes to 100 000 bytes whose length says 0, and then
  # says about 2 MB.
  big <- komp_compress(rep(charToRaw("A"), 100000L), "snappy-raw")
  lie <- big
  lie[1:4] <- as.raw(0)
  expect_codec_error(komp_decompress(lie, "snappy-raw"), "zukomp_invalid_data")
  lie[1:4] <- as.raw(c(0xff, 0xff, 0xff, 0x00))
  expect_codec_error(komp_decompress(lie, "snappy-raw"), "zukomp_invalid_data")
  # And the three corrupt files upstream ships, each refused.
  m <- read.delim(test_path("fixtures", "snappy-google", "MANIFEST.tsv"),
                  colClasses = "character")
  expect_identical(nrow(m), 3L)
  for (f in m$file) {
    path <- test_path("fixtures", "snappy-google", f)
    z <- readBin(path, "raw", file.size(path))
    expect_error(komp_decompress(z, "snappy-raw"), class = "zukomp_error",
                 info = f)
    expect_error(zu_test_stream(z, "snappy-raw", "decode", in_chunk = 7L,
                                out_chunk = 4096L),
                 class = "zukomp_error", info = f)
  }
})

test_that("the Google vectors are the files upstream ships", {
  m <- read.delim(test_path("fixtures", "snappy-google", "MANIFEST.tsv"),
                  colClasses = "character")
  on_disk <- setdiff(list.files(test_path("fixtures", "snappy-google")),
                     c("MANIFEST.tsv", "README"))
  expect_setequal(on_disk, m$file)
  skip_if_not(nzchar(Sys.which("shasum")) || nzchar(Sys.which("sha256sum")))
  for (i in seq_len(nrow(m))) {
    path <- test_path("fixtures", "snappy-google", m$file[i])
    cmd <- if (nzchar(Sys.which("sha256sum"))) "sha256sum" else "shasum"
    args <- if (cmd == "shasum") c("-a", "256", shQuote(path)) else shQuote(path)
    got <- strsplit(system2(cmd, args, stdout = TRUE), " ")[[1]][1]
    expect_identical(got, m$sha256[i], info = m$file[i])
  }
})

# -- the reference encoder's streams ------------------------------------------

test_that("both snappy codecs decode python-snappy's streams at every chunking", {
  for (codec in c("snappy-raw", "snappy-frame")) {
    m <- fixture_manifest(codec)
    expect_gte(nrow(m), 6L)
    for (i in seq_len(nrow(m))) {
      row <- m[i, ]
      z <- fixture_bytes(codec, row$file)
      want <- fixture_plaintext(row)
      expect_identical(komp_decompress(z, codec), want, info = row$file)
      for (n in c(1L, 3L, 64L, 4096L)) {
        expect_identical(
          zu_test_stream(z, codec, "decode", in_chunk = n, out_chunk = n),
          want, info = sprintf("%s in/out %d", row$file, n))
      }
    }
  }
})

test_that("python-snappy's framed streams are detected; raw blocks are not", {
  m <- fixture_manifest("snappy-frame")
  for (f in m$file[m$payload != "empty"]) {
    expect_identical(komp_detect(fixture_bytes("snappy-frame", f)),
                     "snappy-frame", info = f)
  }
  expect_identical(komp_detect(fixture_bytes("snappy-raw", "py_ascii.bin")),
                   NA_character_)
})

# -- round trips ----------------------------------------------------------------

test_that("both snappy codecs round-trip every payload kind", {
  withr::local_seed(23L)
  for (codec in c("snappy-raw", "snappy-frame")) {
    for (kind in payload_kinds()) {
      x <- new_payload(kind, 4096L)
      expect_roundtrip(x, codec)
      expect_identical(komp_decompress(komp_compress(x, codec), codec), x,
                       info = paste(codec, kind))
    }
    # No level axis: the abstract names all mean the one behaviour.
    x <- new_payload("ascii", 2048L)
    for (lvl in list(NULL, "fast", "default", "best", 0L)) {
      expect_identical(
        komp_decompress(komp_compress(x, codec, level = lvl), codec), x)
    }
    expect_codec_error(komp_compress(x, codec, level = 1L),
                       "zukomp_invalid_argument")
  }
})

test_that("both snappy codecs stream correctly at every chunk boundary", {
  x <- new_payload("structured", 3001L)
  for (codec in c("snappy-raw", "snappy-frame")) {
    for (n in chunk_sizes()) {
      expect_chunked_roundtrip(x, codec, n, n)
    }
  }
  # Past one 64 KiB chunk and past carquet's 64 KiB blocks, through a
  # one-byte output window.
  y <- new_payload("ascii", 140000L)
  for (codec in c("snappy-raw", "snappy-frame")) {
    expect_chunked_roundtrip(y, codec, 4096L, 1L)
  }
})

test_that("snappy-frame writes 64 KiB chunks, compressed when that pays", {
  x <- c(new_payload("ascii", 65536L), lcg_bytes(65536L), raw(100L))
  z <- komp_compress(x, "snappy-frame")
  expect_identical(z[1:10], snappy_stream_id())
  k <- snappy_chunks(z)
  expect_identical(vapply(k, `[[`, integer(1), "type"),
                   c(0xffL, 0x00L, 0x01L, 0x00L))
  # The incompressible chunk is stored: its checksum, then its bytes.
  expect_identical(k[[3]]$body[-(1:4)], lcg_bytes(65536L))
  expect_identical(komp_decompress(z, "snappy-frame"), x)
  # And an empty input is the stream identifier alone.
  expect_identical(komp_compress(raw(0), "snappy-frame"), snappy_stream_id())
})

test_that("a snappy-frame flush ends a chunk, which decodes at once", {
  x <- new_payload("ascii", 1000L)
  z <- zu_test_stream(x, "snappy-frame", "encode", in_chunk = 100L,
                      flush_every = 1)
  k <- snappy_chunks(z)
  expect_length(k, 11L)                 # the identifier, then ten chunks
  expect_identical(komp_decompress(z, "snappy-frame"), x)
})

# -- the framing format -------------------------------------------------------

test_that("snappy-frame follows the framing format's chunk rules", {
  x <- new_payload("ascii", 3000L)
  z <- komp_compress(x, "snappy-frame")
  k <- snappy_chunks(z)
  data <- k[[2]]
  # The stream identifier may come again, and is then ignored: that is how
  # two streams concatenate.
  expect_identical(komp_decompress(c(z, z), "snappy-frame"), c(x, x))
  # Padding (0xfe) and the reserved skippable chunks (0x80-0xfd) are
  # skipped unread, empty or not.
  for (type in c(0xfe, 0x80, 0xfd)) {
    for (body in list(raw(0), as.raw(1:9))) {
      s <- snappy_unchunk(list(k[[1]], list(type = type, body = body), data,
                               list(type = type, body = body)))
      expect_identical(komp_decompress(s, "snappy-frame"), x,
                       info = sprintf("type %02x", type))
    }
  }
  # The reserved unskippable chunks (0x02-0x7f) are refused.
  for (type in c(0x02, 0x7f)) {
    s <- snappy_unchunk(list(k[[1]], list(type = type, body = raw(4)), data))
    expect_codec_error(komp_decompress(s, "snappy-frame"),
                       "zukomp_invalid_data")
  }
  # The stream must open with a stream identifier, of the right length and
  # the right bytes.
  expect_codec_error(komp_decompress(snappy_unchunk(list(data)), "snappy-frame"),
                     "zukomp_invalid_data")
  padded_first <- snappy_unchunk(list(list(type = 0xfe, body = raw(2)), k[[1]],
                                      data))
  expect_codec_error(komp_decompress(padded_first, "snappy-frame"),
                     "zukomp_invalid_data")
  bad_id <- z
  bad_id[5] <- charToRaw("S")
  expect_codec_error(komp_decompress(bad_id, "snappy-frame"),
                     "zukomp_invalid_data")
  long_id <- snappy_unchunk(list(list(type = 0xff, body = c(k[[1]]$body, raw(1))),
                                 data))
  expect_codec_error(komp_decompress(long_id, "snappy-frame"),
                     "zukomp_invalid_data")
  # A data chunk shorter than its checksum.
  for (type in c(0x00, 0x01)) {
    s <- snappy_unchunk(list(k[[1]], list(type = type, body = raw(3))))
    expect_codec_error(komp_decompress(s, "snappy-frame"),
                       "zukomp_invalid_data")
  }
  # A compressed chunk is at least its block's length.
  s <- snappy_unchunk(list(k[[1]], list(type = 0x00, body = raw(4))))
  expect_codec_error(komp_decompress(s, "snappy-frame"), "zukomp_invalid_data")
})

test_that("snappy-frame holds chunks to 64 KiB of data", {
  sid <- snappy_chunks(komp_compress(raw(0), "snappy-frame"))[[1]]
  # An uncompressed chunk of 65536 bytes is the largest there is; one byte
  # more is refused before its checksum is read.
  big <- komp_compress(lcg_bytes(65536L), "snappy-frame")
  expect_identical(snappy_chunks(big)[[2]]$type, 0x01L)
  expect_identical(komp_decompress(big, "snappy-frame"), lcg_bytes(65536L))
  # One under, either chunk type (ZU_INT_SNAPPY_CHUNK - 1).
  for (x in list(lcg_bytes(65535L), raw(65535L))) {
    z <- komp_compress(x, "snappy-frame")
    expect_length(snappy_chunks(z), 2L)
    expect_identical(komp_decompress(z, "snappy-frame"), x)
  }
  over <- snappy_unchunk(list(sid, list(type = 0x01, body = raw(65541L))))
  expect_codec_error(komp_decompress(over, "snappy-frame"),
                     "zukomp_invalid_data")
  # A compressed chunk whose block declares more than 64 KiB.
  blk <- komp_compress(raw(65537L), "snappy-raw")
  over <- snappy_unchunk(list(sid, list(type = 0x00, body = c(raw(4), blk))))
  expect_codec_error(komp_decompress(over, "snappy-frame"),
                     "zukomp_invalid_data")
  # A compressed body past what any encoder writes for 64 KiB, 76490
  # bytes, is beyond this build rather than invalid (design 7).
  huge <- snappy_unchunk(list(sid, list(type = 0x00, body = raw(4L + 76491L))))
  expect_codec_error(komp_decompress(huge, "snappy-frame"),
                     "zukomp_unsupported_codec")
  for (n in c(76489L, 76490L)) {
    edge <- snappy_unchunk(list(sid, list(type = 0x00, body = raw(4L + n))))
    expect_codec_error(komp_decompress(edge, "snappy-frame"),
                       "zukomp_invalid_data", info = n)
  }
})

test_that("a snappy-frame checksum failure is a checksum error", {
  # Every byte of every chunk's masked CRC-32C, compressed and stored.
  for (x in list(new_payload("ascii", 3000L), lcg_bytes(3000L))) {
    z <- komp_compress(x, "snappy-frame")
    for (off in 15:18) {
      bad <- z
      bad[off] <- as.raw(bitwXor(as.integer(bad[off]), 0x01))
      expect_codec_error(komp_decompress(bad, "snappy-frame"),
                         "zukomp_checksum_error", info = off)
    }
  }
  # And a stored byte flipped under a good checksum.
  z <- komp_compress(lcg_bytes(3000L), "snappy-frame")
  z[100] <- as.raw(bitwXor(as.integer(z[100]), 0x80))
  expect_codec_error(komp_decompress(z, "snappy-frame"), "zukomp_checksum_error")
})

# -- truncation -------------------------------------------------------------

test_that("snappy-frame reports a cut inside a chunk as truncation", {
  # Design 7: the decoder parses every chunk header, so a cut inside a
  # chunk is visible. A cut between chunks is a valid shorter stream -- the
  # format has no end marker -- which only an expected size can catch.
  x <- new_payload("ascii", 140000L)
  z <- komp_compress(x, "snappy-frame")
  k <- snappy_chunks(z)
  ends <- cumsum(vapply(k, function(c) 4L + length(c$body), integer(1)))
  plain <- cumsum(c(0L, vapply(k[-1], function(c) {
    if (c$type == 0x01) length(c$body) - 4L else NA_integer_
  }, integer(1))))
  for (i in c(seq_len(40L), ends[1:3] + rep(c(-1L, 0L, 1L), each = 3L),
              length(z) - 1L)) {
    got <- tryCatch(komp_decompress(z[seq_len(i)], "snappy-frame"),
                    zukomp_error = function(e) class(e)[1])
    if (i %in% ends) {
      expect_type(got, "raw")
      expect_identical(got, x[seq_along(got)], info = i)
    } else {
      expect_identical(got, "zukomp_truncated", info = i)
    }
  }
  expect_codec_error(
    zu_test_stream(z[seq_len(ends[2])], "snappy-frame", "decode",
                   expected_size = length(x)),
    "zukomp_invalid_data")
})

test_that("snappy-raw reports a cut length as truncation, a cut block as invalid", {
  x <- new_payload("ascii", 4096L)
  z <- komp_compress(x, "snappy-raw")
  expect_identical(as.integer(z[1:2]), c(0x80L, 0x20L))   # two-byte length
  for (i in seq_len(length(z) - 1L)) {
    expect_codec_error(komp_decompress(z[seq_len(i)], "snappy-raw"),
                       if (i < 2L) "zukomp_truncated" else "zukomp_invalid_data",
                       info = sprintf("truncated to %d of %d", i, length(z)))
  }
  # A block is the whole input: anything after it is part of it.
  expect_codec_error(komp_decompress(c(z, as.raw(0)), "snappy-raw"),
                     "zukomp_invalid_data")
})

# -- snappy-raw's declared length ---------------------------------------------

test_that("snappy-raw checks a declared length before allocating for it", {
  # A block may say it decodes to 4 GiB in five bytes. It is refused unread
  # where the format cannot reach that length from the bytes given (64 out
  # of 3 at best), where it exceeds max_output, and where it disagrees with
  # the caller's expected size -- before any allocation, so a bomb costs
  # nothing.
  claim <- as.raw(c(0xff, 0xff, 0xff, 0xff, 0x0f, 0x00))
  expect_codec_error(komp_decompress(claim, "snappy-raw", max_output = NULL),
                     "zukomp_invalid_data")
  expect_codec_error(komp_decompress(claim, "snappy-raw", max_output = 1e6),
                     "zukomp_output_limit")
  x <- new_payload("zeros", 50000L)
  z <- komp_compress(x, "snappy-raw")
  expect_lt(length(z) * 21, length(x))   # nearly the format's best ratio
  expect_identical(komp_decompress(z, "snappy-raw"), x)
  expect_codec_error(
    zu_test_stream(z, "snappy-raw", "decode", expected_size = 49999),
    "zukomp_invalid_data")
  expect_identical(
    zu_test_stream(z, "snappy-raw", "decode", expected_size = 50000), x)
  expect_codec_error(
    zu_test_stream(z, "snappy-raw", "decode", expected_size = 50000,
                   max_output = 49999),
    "zukomp_output_limit")
  expect_identical(zu_test_decompress_one(z, "snappy-raw", 50000L, 50000), x)
})

test_that("snappy-raw refuses a declared length on the call that completes it (#186)", {
  # The length is the block's first five bytes at most, so whatever more
  # input cannot change -- max_output, the expected size, the length's own
  # encoding -- is decided then, with nothing taken, and not at ZU_FINISH
  # after every byte offered has been copied.
  claim <- c(as.raw(c(0xff, 0xff, 0xff, 0xff, 0x0f)), raw(65536))
  whole <- list(step_process(length(claim), room = 0L), step_finish(room = 0L))
  res <- zu_test_sequence(claim, "snappy-raw", "decode", whole, max_output = 10)
  expect_identical(res$status[[1]], "ZU_ERR_OUTPUT_LIMIT")
  expect_identical(res$consumed[[1]], 0)
  res <- zu_test_sequence(claim, "snappy-raw", "decode", whole,
                          expected_size = 100)
  expect_identical(res$status[[1]], "ZU_ERR_INVALID_DATA")
  expect_identical(res$consumed[[1]], 0)
  # The length straddling two calls: undecided, then refused.
  res <- zu_test_sequence(
    claim, "snappy-raw", "decode",
    list(step_process(2L, room = 0L),
         step_process(length(claim) - 2L, room = 0L)),
    max_output = 10)
  expect_identical(res$status, c("ZU_NEED_INPUT", "ZU_ERR_OUTPUT_LIMIT"))
  expect_identical(res$consumed, c(2, 0))
  # A length that runs past five bytes, refused once five are seen.
  bad <- c(as.raw(rep(0x80, 5L)), raw(100))
  res <- zu_test_sequence(
    bad, "snappy-raw", "decode",
    list(step_process(4L, room = 0L), step_process(101L, room = 0L)))
  expect_identical(res$status, c("ZU_NEED_INPUT", "ZU_ERR_INVALID_DATA"))
  # A limit the length fits takes the input; the expansion bound, which
  # needs all of it, refuses the block at the end.
  res <- zu_test_sequence(claim, "snappy-raw", "decode", whole,
                          max_output = 2^32 - 1)
  expect_identical(res$status, c("ZU_NEED_INPUT", "ZU_ERR_INVALID_DATA"))
  expect_identical(res$consumed[[1]], as.double(length(claim)))
  # The whole-buffer loop hands 64 KiB slices: the class it always had.
  expect_codec_error(
    zu_test_stream(claim, "snappy-raw", "decode", in_chunk = 65536L,
                   max_output = 10),
    "zukomp_output_limit")
})

test_that("snappy-raw holds no more input than a block of its length can need (#186)", {
  # Six input bytes per decoded byte is the most a valid block spends: a
  # one-byte literal whose length takes all four extra bytes the format
  # allows. A block of n bytes is therefore at most its length plus 6n, and
  # a byte past that is refused as it arrives.
  n <- 1000L
  x <- as.raw(97L + (seq_len(n) - 1L) %% 26L)
  lit6 <- function(b) c(as.raw(c(0xfc, 0, 0, 0, 0)), b)   # tag 63: four
  lit5 <- function(b) c(as.raw(c(0xf8, 0, 0, 0)), b)      # tag 62: three
  head <- snappy_varint(n)
  cap <- length(head) + 6L * n
  at <- c(head, do.call(c, lapply(x, lit6)))
  below <- c(head, lit5(x[1]), do.call(c, lapply(x[-1], lit6)))
  over <- c(at, as.raw(0))
  expect_identical(c(length(below), length(at)), c(cap - 1L, cap))
  for (z in list(below, at)) {
    expect_identical(komp_decompress(z, "snappy-raw"), x)
    for (k in c(1L, 7L, 4096L)) {
      expect_identical(
        zu_test_stream(z, "snappy-raw", "decode", in_chunk = k, out_chunk = k),
        x, info = sprintf("%d bytes in %d", length(z), k))
    }
    res <- zu_test_sequence(z, "snappy-raw", "decode",
                            list(step_process(length(z), room = 0L),
                                 step_finish(room = n)))
    expect_identical(res$status, c("ZU_NEED_INPUT", "ZU_STREAM_END"))
    expect_identical(res$bytes, x)
  }
  # One byte over: refused on the call that brings it, alone or after the
  # rest, with nothing taken by that call.
  res <- zu_test_sequence(over, "snappy-raw", "decode",
                          list(step_process(cap + 1L, room = 0L),
                               step_finish(room = n)))
  expect_identical(res$status[[1]], "ZU_ERR_INVALID_DATA")
  expect_identical(res$consumed[[1]], 0)
  res <- zu_test_sequence(over, "snappy-raw", "decode",
                          list(step_process(cap, room = 0L),
                               step_process(1L, room = 0L)))
  expect_identical(res$status, c("ZU_NEED_INPUT", "ZU_ERR_INVALID_DATA"))
  expect_identical(res$consumed, c(as.double(cap), 0))
  # Whole, at the end, it is the class it always was.
  expect_codec_error(komp_decompress(over, "snappy-raw"), "zukomp_invalid_data")
  for (k in c(1L, 7L, 4096L)) {
    expect_codec_error(
      zu_test_stream(over, "snappy-raw", "decode", in_chunk = k),
      "zukomp_invalid_data")
  }
})

test_that("snappy-raw decodes every valid block split at every byte (#186)", {
  # Admitting the length during the gather must not change a valid block's
  # result wherever the input is split, the length's own bytes included.
  # One expectation per block keeps the sweep inside the CRAN budget.
  blocks <- list(as.raw(c(0x01, 0x00, 0x78)))   # Google's ReadPastEndOfBuffer
  wants <- list(charToRaw("x"))
  m <- fixture_manifest("snappy-raw")
  for (i in seq_len(nrow(m))) {
    blocks[[length(blocks) + 1L]] <- fixture_bytes("snappy-raw", m$file[i])
    wants[[length(wants) + 1L]] <- fixture_plaintext(m[i, ])
  }
  for (b in seq_along(blocks)) {
    z <- blocks[[b]]
    want <- wants[[b]]
    n <- length(z)
    wrong <- integer(0)
    for (k in seq.int(0L, n)) {
      res <- zu_test_sequence(z, "snappy-raw", "decode",
                              list(step_process(k, room = 0L),
                                   step_finish(n - k, room = length(want))))
      if (!identical(res$status[[2]], "ZU_STREAM_END") ||
          !identical(res$bytes, want)) {
        wrong <- c(wrong, k)
      }
    }
    expect_identical(wrong, integer(0), info = sprintf("block %d", b))
  }
})

test_that("snappy-raw's length is 32 bits, in both directions", {
  # ZU_INT_SNAPPY_LEN_MAX. Decoding: 2^32 - 2 and 2^32 - 1 are lengths,
  # admitted and then refused by max_output; 2^32 needs a fifth byte of 16,
  # which is no length at all.
  for (v in list(c(0xfe, 0xff, 0xff, 0xff, 0x0f),
                 c(0xff, 0xff, 0xff, 0xff, 0x0f))) {
    expect_codec_error(
      komp_decompress(as.raw(c(v, 0x00)), "snappy-raw", max_output = 1e6),
      "zukomp_output_limit")
  }
  over <- as.raw(c(0x80, 0x80, 0x80, 0x80, 0x10, 0x00))
  expect_codec_error(
    komp_decompress(over, "snappy-raw", max_output = 1e6),
    "zukomp_invalid_data")
  # Encoding: the bound covers 2^32 - 1 input bytes and refuses 2^32, which
  # the length could not carry. A size_t of 32 bits cannot hold the bound.
  skip_if(.Machine$sizeof.pointer < 8L, "32-bit size_t")
  b <- zu_test_compress_bound(2^32 - 1, "snappy-raw")
  expect_identical(b, 2^32 - 1 + floor((2^32 - 1) / 6) + 32)
  expect_identical(zu_test_compress_bound(2^32, "snappy-raw"), NA_real_)
})

test_that("both snappy codecs give the same bytes by every encoder path", {
  # The raw encoder compresses straight into a window that holds the worst
  # case, and stages otherwise; the two must agree, as must the one-shot.
  x <- new_payload("structured", 70000L)
  for (codec in c("snappy-raw", "snappy-frame")) {
    whole <- komp_compress(x, codec)
    expect_identical(zu_test_stream(x, codec, "encode", in_chunk = 7L,
                                    out_chunk = 5L), whole, info = codec)
    expect_identical(as.vector(zu_test_compress_one(x, codec)), whole,
                     info = codec)
    b <- zu_test_compress_bound(length(x), codec)
    expect_gte(b, length(whole))
  }
  expect_identical(zu_test_compress_bound(0, "snappy-frame") >= 10, TRUE)
})
