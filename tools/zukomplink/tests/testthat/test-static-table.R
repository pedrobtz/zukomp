# zukomp's codecs through zukomp_static_api() (#173): linked out of
# libzukomp.a, with zukomp.h alone and LinkingTo alone.

test_that("the static table lists every built-in codec and refuses registration", {
  t <- static_table()
  expect_identical(t$abi_version, 1L)
  expect_gt(t$struct_size, 0L)
  expect_setequal(t$codecs, all_codecs())
  # Complete and immutable (#146): there is no registry to write into.
  expect_identical(t$register, "ZU_ERR_UNSUPPORTED")
})

test_that("the static table decodes every reference-encoded fixture", {
  m <- fixture_manifest()
  # Every codec with a reference encoder has rows: identity has none.
  expect_setequal(unique(m$codec), setdiff(all_codecs(), "identity"))
  for (i in seq_len(nrow(m))) {
    row <- m[i, ]
    bytes <- read_bytes(row$path)
    want <- fixture_plaintext(row)
    n <- length(want)
    info <- paste(row$codec, row$file)
    # One shot, the buffer exactly the decoded length, max_output exactly
    # that too, and the length passed as EXPECTED_SIZE: a container reader.
    r <- static_decompress(bytes, row$codec, cap = n, max_output = n,
                           expected_size = n)
    expect_identical(r$status, "ZU_OK", info = info)
    expect_identical(r$bytes, want, info = info)
    # Streaming through the same table, at the harshest split on both
    # sides (97-byte input steps for the larger streams, to keep it quick).
    s <- static_decode_stream(bytes, row$codec, cap = n + 1,
                              chunk = if (length(bytes) > 2000) 97L else 1L,
                              out_chunk = 7L, max_output = n)
    expect_identical(s$status, "ZU_STREAM_END", info = info)
    expect_identical(s$bytes, want, info = info)
  }
})

test_that("the static table's output limit binds at limit - 1, limit, limit + 1", {
  m <- fixture_manifest()
  m <- m[m$n > 1, ]
  for (codec in unique(m$codec)) {
    row <- m[m$codec == codec, ][1, ]
    bytes <- read_bytes(row$path)
    want <- fixture_plaintext(row)
    n <- length(want)
    info <- paste(codec, row$file)
    under <- static_decompress(bytes, codec, cap = n + 1, max_output = n - 1)
    expect_identical(under$status, "ZU_ERR_OUTPUT_LIMIT", info = info)
    for (lim in c(n, n + 1)) {
      ok <- static_decompress(bytes, codec, cap = n + 1, max_output = lim)
      expect_identical(ok$status, "ZU_OK", info = info)
      expect_identical(ok$bytes, want, info = info)
    }
  }
})

test_that("snappy-raw refuses Google's malformed inputs through the static table", {
  dir <- file.path(fixture_dir(), "snappy-google")
  m <- utils::read.delim(file.path(dir, "MANIFEST.tsv"),
                         colClasses = "character")
  expect_gt(nrow(m), 0L)
  for (f in m$file) {
    r <- static_decompress(read_bytes(file.path(dir, f)), "snappy-raw",
                           cap = 1e6, max_output = 1e6)
    expect_true(startsWith(r$status, "ZU_ERR_"), info = f)
    expect_length(r$bytes, 0L)
  }
})

test_that("every codec round-trips through the static table", {
  payloads <- list(raw(0), as.raw(0:255),
                   charToRaw(strrep("zukomp's codecs in libzukomp.a\n", 3000)))
  for (codec in all_codecs()) {
    for (p in payloads) {
      info <- paste(codec, length(p))
      enc <- static_compress(p, codec)
      expect_identical(enc$status, "ZU_OK", info = info)
      dec <- static_decompress(enc$bytes, codec, cap = length(p),
                               max_output = length(p),
                               expected_size = length(p))
      expect_identical(dec$status, "ZU_OK", info = info)
      expect_identical(dec$bytes, p, info = info)
    }
  }
})
