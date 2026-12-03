# The Compound File reader (roadmap Stage 4, design sections 2, 5 and 6).
# The oracle is Python's olefile, the reference reader of design section 7,
# fed the same files: every storage's and stream's path, type, size,
# modified time and bytes are compared with what it reads. The files are
# the trees helper-cfbbuild.R writes in each version and zuxlsx's OLE2
# fixtures, two of them written by msoffcrypto-tool.

test_that("every path, type, size, time and stream matches olefile's", {
  python <- olefile_python()
  for (path in cfb_corpus()) {
    want <- olefile_read(path, python)
    expect_false(is.null(want), info = path)
    for (x in list(path, read_bytes(path))) {
      got <- zuarchive_cfb_read(x)
      expect_identical(got$name, want$name, info = path)
      expect_identical(got$type, want$type, info = path)
      expect_identical(got$size, want$size, info = path)
      expect_equal(got$mtime, want$mtime, tolerance = 1e-6, info = path)
      # A stream olefile refuses (NULL) zuarchive refuses too, as
      # zuarchive_error_malformed, and the other way round.
      expect_identical(got$data, want$data, info = path)
    }
  }
})

test_that("the differential's one refusal is one both readers make", {
  # zuxlsx's synthetic encrypted-agile.xlsx keeps EncryptionInfo (293
  # bytes) in regular sectors and has no mini stream, which [MS-CFB] 2.6.3
  # does not allow under the 4096-byte cutoff. olefile, asked to refuse
  # incorrect files, refuses it; so does zuarchive, and reads the rest.
  python <- olefile_python()
  path <- cfb_fixture("zuxlsx/encrypted-agile.xlsx")
  want <- olefile_read(path, python)
  info <- want$name == "Root Entry/EncryptionInfo"
  expect_null(want$data[[which(info)]])
  z <- archive_open(path)
  expect_error(
    archive_read(z, "Root Entry/EncryptionInfo"),
    class = "zuarchive_error_malformed"
  )
  expect_length(archive_read(z, "Root Entry/EncryptedPackage"), 8200L)
})

test_that("versions 3 and 4 of one tree list and read the same", {
  v3 <- archive_open(cfb_fixture("v3-tree.cfb"))
  v4 <- archive_open(cfb_fixture("v4-tree.cfb"))
  expect_identical(archive_list(v3), archive_list(v4))
  for (name in cfb_streams(v3)) {
    expect_identical(archive_read(v3, name), archive_read(v4, name),
                     info = name)
  }
})

test_that("the listing is the tree in order, each storage before its children", {
  # Decided for Stage 4 (design section 5): each storage's children in the
  # order [MS-CFB] 2.6.4 sorts them (shorter names first, then by
  # upper-cased UTF-16 code unit), each storage followed by its own
  # children, depth first.
  l <- archive_list(archive_open(cfb_fixture("v3-tree.cfb")))
  r <- function(...) paste0("Root Entry/", c(...))
  expect_identical(
    l$name,
    r(
      "d1", "d1/d2", "d1/d2/d3", "d1/d2/d3/d4", "d1/d2/d3/d4/d5",
      "d1/d2/d3/d4/d5/d6", "d1/d2/d3/d4/d5/d6/leaf",
      "one", # 3 code units: "O" (0x4F) before U+65E5
      "\u65e5\u672c\u8a9e",
      "empty",
      "key \U0001F511", # 6 code units, the surrogate pair two of them
      "mini63", "mini64", "mini65",
      "\001CompObj",
      "\u00dcn\u00efc\u00f6d\u00e9 \u2713",
      "ObjectPool", "ObjectPool/_1234", "ObjectPool/_1234/\001Ole",
      "ObjectPool/_1234/Contents",
      "above-cutoff", "below-cutoff", "WordDocument",
      "Empty storage",
      "\005SummaryInformation"
    )
  )
  expect_identical(Encoding(l$name[l$name == r("\u65e5\u672c\u8a9e")]),
                   "UTF-8")
  expect_identical(
    l$type[l$name %in% r("d1", "ObjectPool", "Empty storage")],
    rep("directory", 3)
  )
  expect_true(all(l$size[l$type == "directory"] == 0))
  # Nothing in a Compound File is compressed or encrypted.
  expect_identical(unique(l$method), "stored")
  expect_identical(l$compressed, l$size)
  expect_false(any(l$encrypted))
  # A zero time is none; the one storage given a time has it.
  expect_identical(
    format(l$mtime[l$name == r("ObjectPool")], "%Y-%m-%d %H:%M:%S",
           tz = "UTC"),
    "2026-12-02 12:34:56"
  )
  expect_true(all(is.na(l$mtime[l$name != r("ObjectPool")])))
  expect_s3_class(l$mtime, "POSIXct")
  expect_identical(attr(l$mtime, "tzone"), "UTC")
})

test_that("streams of every size class read the same whole and in chunks", {
  z <- archive_open(cfb_fixture("v4-tree.cfb"))
  # One expectation per stream over a record per chunk size (#12).
  for (name in cfb_streams(z)) {
    whole <- archive_read(z, name)
    n <- length(whole)
    got_s <- want_s <- list()
    for (chunk in unique(pmax(1, c(1, 63, 64, 65, 511, 512, 513, 4096,
                                   n - 1, n, n + 1)))) {
      key <- as.character(chunk)
      got <- stream_all(z, name, chunk)
      k <- length(got$lengths)
      got_s[[key]] <- list(
        bytes = got$bytes, n = got$n,
        whole_pieces = all(got$lengths[-k] == chunk),
        last_fits = k == 0 || got$lengths[k] <= chunk
      )
      want_s[[key]] <- list(bytes = whole, n = as.numeric(n),
                            whole_pieces = TRUE, last_fits = TRUE)
    }
    expect_identical(got_s, want_s, info = name)
  }
})

test_that("paths are matched byte for byte; a storage reads as no bytes", {
  z <- archive_open(cfb_fixture("v3-tree.cfb"))
  expect_length(archive_read(z, "Root Entry/one"), 1L)
  # [MS-CFB] compares names case-insensitively; zuarchive matches the
  # names archive_list() shows exactly, as it does for ZIP (design 5).
  for (name in c("Root Entry/ONE", "root entry/one", "one", "/one",
                 "Root Entry/one/", "Root Entry")) {
    expect_error(archive_read(z, name), class = "zuarchive_error_not_found",
                 info = name)
  }
  expect_identical(archive_read(z, "Root Entry/ObjectPool"), raw(0))
  expect_identical(archive_read(z, "Root Entry/empty"), raw(0))
  expect_identical(
    archive_stream(z, "Root Entry/Empty storage", function(x) stop("no")),
    0
  )
  # Non-ASCII and control-character names, given as R strings, and a
  # name in latin1, which is compared after conversion to UTF-8.
  expect_length(archive_read(z, "Root Entry/\u65e5\u672c\u8a9e"), 30L)
  expect_length(archive_read(z, "Root Entry/\005SummaryInformation"), 4096L)
  expect_length(archive_read(z, "Root Entry/key \U0001F511"), 7L)
  pool <- cfb_build(list("\u00dcn\u00efc\u00f6d\u00e9" = as.raw(1:3)))
  latin1 <- iconv("Root Entry/\u00dcn\u00efc\u00f6d\u00e9", "UTF-8", "latin1")
  expect_identical(Encoding(latin1), "latin1")
  expect_identical(archive_read(archive_open(pool), latin1), as.raw(1:3))
})

test_that("as = \"text\" reads a UTF-8 stream and refuses binary ones", {
  text <- "caf\u00e9 \u2713\n"
  bytes <- cfb_build(list(t = charToRaw(enc2utf8(text)), b = as.raw(0:9)))
  z <- archive_open(bytes)
  got <- archive_read(z, "Root Entry/t", as = "text")
  expect_identical(got, text)
  expect_identical(Encoding(got), "UTF-8")
  expect_error(archive_read(z, "Root Entry/b", as = "text"),
               class = "zuarchive_error_format")
})

test_that("a file with no entries lists none", {
  z <- archive_open(cfb_build(list()))
  l <- archive_list(z)
  expect_identical(nrow(l), 0L)
  expect_named(l, c("name", "size", "compressed", "method", "mtime", "type",
                    "encrypted"))
})

test_that("a non-Compound File opened as one is malformed", {
  for (x in list(fixture("cfb-header.cfb"), read_bytes(fixture("random.bin")),
                 as.raw(rep(0xD0, 600)))) {
    z <- archive_open(x, format = "cfb")
    expect_error(archive_list(z), class = "zuarchive_error_malformed")
  }
})

test_that("version 3 ignores a size's high 32 bits; version 4 counts them", {
  # [MS-CFB] 2.6.3: a version 3 writer may leave garbage there, and a
  # reader must ignore it.
  data <- as.raw(1:100)
  v3 <- cfb_build(list(s = data))
  v3 <- cfb_put32(v3, cfb_entry_at(v3, "s") + 0x7C, 0xDEADBEEF)
  z <- archive_open(v3)
  expect_identical(archive_list(z)$size, 100)
  expect_identical(archive_read(z, "Root Entry/s"), data)
  v4 <- cfb_build(list(s = data), version = 4L)
  v4 <- cfb_put32(v4, cfb_entry_at(v4, "s") + 0x7C, 1)
  expect_error(archive_list(archive_open(v4)),
               class = "zuarchive_error_malformed")
})

test_that("header fields the format fixes are checked", {
  bytes <- cfb_build(list(s = as.raw(1:10)))
  set <- function(at, value) {
    b <- bytes
    b[at + seq_along(value)] <- as.raw(value)
    b
  }
  bad <- list(
    signature = set(0, 0),
    version_5 = set(0x1A, c(5, 0)),
    v3_with_v4_shift = set(0x1E, c(12, 0)),
    v4_with_v3_shift = set(0x1A, c(4, 0)),
    mini_shift = set(0x20, 7),
    cutoff = cfb_put32(bytes, 0x38, 8192),
    difat_count = cfb_put32(bytes, 0x48, 1e6),
    fat_sector = cfb_put32(bytes, 0x4C, 1e6),
    dir_start = cfb_put32(bytes, 0x30, 0xFFFFFFFE),
    minifat_start = cfb_put32(bytes, 0x3C, 1e6),
    mini_stream_size = cfb_put32(
      bytes, cfb_entry_at(bytes, "Root Entry") + 0x78, 1e9
    ),
    short = bytes[1:511],
    v4_short = cfb_build(list(s = as.raw(1:10)), version = 4L)[1:4095]
  )
  for (name in names(bad)) {
    z <- archive_open(bad[[name]], format = "cfb")
    expect_error(archive_list(z), class = "zuarchive_error_malformed",
                 info = name)
  }
  # FREESECT where the mini-FAT would start means no mini-FAT, as
  # ENDOFCHAIN does: a file with no small streams still reads.
  big <- cfb_build(list(s = as.raw(rep(1:255, 20))))
  expect_identical(cfb_le32(big, 0x3C), 0xFFFFFFFE)
  z <- archive_open(cfb_put32(big, 0x3C, 0xFFFFFFFF))
  expect_identical(archive_read(z, "Root Entry/s"), as.raw(rep(1:255, 20)))
})

test_that("a truncated file gives an error or the right bytes, never others", {
  # Lengths through a real file (zuxlsx's msoffcrypto-tool fixture): every
  # one through the header and the first sectors, every sector edge and
  # the byte either side, and a seeded sample of the rest. A stream the cut
  # file still holds must come back exactly; one it does not is a classed
  # error, never a short or padded copy.
  src <- read_bytes(cfb_fixture("zuxlsx/two-sheets-encrypted.xlsx"))
  z <- archive_open(src)
  names <- cfb_streams(z)
  want <- lapply(names, function(n) archive_read(z, n))
  edges <- outer(seq(512, length(src), 512), -1:1, `+`)
  withr::local_seed(7)
  lengths <- sort(unique(c(
    0:1024,
    edges[edges < length(src)],
    sample(length(src) - 1, 500)
  )))
  outcome <- vapply(lengths, function(n) {
    got <- tryCatch(
      {
        zz <- archive_open(src[seq_len(n)], format = "cfb")
        archive_list(zz)
        lapply(names, function(m) {
          tryCatch(archive_read(zz, m), zuarchive_error = function(e) "refused")
        })
      },
      zuarchive_error = function(e) "refused"
    )
    if (identical(got, "refused")) {
      return("refused")
    }
    ok <- mapply(function(g, w) identical(g, "refused") || identical(g, w),
                 got, want)
    if (all(ok)) "exact" else paste("wrong at", n)
  }, "")
  expect_identical(setdiff(outcome, c("refused", "exact")), character(0))
})

test_that("random damage to the tables gives a result or a classed condition", {
  # The bytes that steer the reader: header, FAT and directory. A changed
  # size is a different stream, so this asserts only that every read is a
  # classed condition or exactly the size listed.
  src <- read_bytes(cfb_fixture("zuxlsx/two-sheets-encrypted.xlsx"))
  dir_at <- cfb_sector_at(src, cfb_le32(src, 0x30))
  fat_at <- cfb_sector_at(src, cfb_le32(src, 0x4C))
  targets <- c(0:511, fat_at + 0:511, dir_at + 0:1023)
  withr::local_seed(42)
  outcome <- vapply(seq_len(1500), function(i) {
    bytes <- src
    at <- sample(targets, sample(1:4, 1))
    bytes[at + 1] <- as.raw(sample(0:255, length(at), TRUE))
    tryCatch(
      {
        z <- archive_open(bytes, format = "cfb")
        l <- archive_list(z)
        all(mapply(function(n, size) {
          got <- tryCatch(archive_read(z, n), zuarchive_error = function(e) NULL)
          is.null(got) || length(got) == size
        }, l$name, ifelse(l$type == "file", l$size, 0)))
      },
      zuarchive_error = function(e) {
        any(paste0("zuarchive_error_", zuarchive_error_kinds) %in% class(e))
      }
    )
  }, NA)
  expect_true(all(outcome))
})

test_that("a FAT past the header's 109 entries is followed into the DIFAT", {
  skip_on_cran()
  # 110 FAT sectors of 128 entries: a stream of 7.3 MB.
  withr::local_seed(1)
  streams <- list(large = as.raw(sample(0:255, 7.3e6, TRUE)),
                  small = as.raw(1:10))
  bytes <- cfb_build(streams)
  expect_gte(cfb_le32(bytes, 0x48), 1) # DIFAT sectors in use
  path <- withr::local_tempfile(fileext = ".cfb")
  writeBin(bytes, path)
  for (x in list(bytes, path)) {
    z <- archive_open(x)
    expect_identical(archive_read(z, "Root Entry/large"), streams$large)
    expect_identical(archive_read(z, "Root Entry/small"), streams$small)
  }
  # The DIFAT's own failures: its sector past the end, and a FAT count the
  # DIFAT cannot supply.
  for (bad in list(cfb_put32(bytes, 0x44, 1e6),
                   cfb_put32(bytes, 0x2C, cfb_le32(bytes, 0x2C) + 1))) {
    expect_error(archive_list(archive_open(bad)),
                 class = "zuarchive_error_malformed")
  }
  # And olefile reads the same bytes (by their MD5: 7.3 MB is a lot of hex).
  want <- olefile_read(path, olefile_python(), md5 = TRUE)
  expect_identical(want$data[[which(want$name == "Root Entry/large")]],
                   md5_raw(streams$large))
})

test_that("a malformed chain hands the callback nothing", {
  # The whole chain is walked before the first byte goes over, so what the
  # caller holds after the failure is nothing at all (correctness.md,
  # "delivered before error").
  for (case in list(
    list(file = "cfb-fat-loop.cfb", member = "big"),
    list(file = "cfb-truncated.cfb", member = "big"),
    list(file = "cfb-minifat-cycle.cfb", member = "a"),
    list(file = "cfb-size-chain.cfb", member = "big")
  )) {
    z <- archive_open(hostile(case$file))
    calls <- 0
    err <- expect_error(
      archive_stream(z, paste0("Root Entry/", case$member),
                     function(chunk) calls <<- calls + 1, chunk_size = 1),
      class = "zuarchive_error_malformed"
    )
    expect_identical(err$delivered, 0, info = case$file)
    expect_identical(calls, 0, info = case$file)
  }
})

test_that("a stream cut short past its first 64 KiB hands the callback nothing", {
  # The reader reads runs of adjacent sectors up to 64 KiB at a time; a
  # stream of 70000 bytes takes two. Cutting the file inside the stream's
  # last sector must be found when the chain is checked, before the first
  # run goes over, not when the second run is read.
  withr::local_seed(70000)
  big <- as.raw(sample.int(256, 70000, replace = TRUE) - 1L)
  bytes <- cfb_build(list(big = big))
  expect_identical(archive_read(archive_open(bytes), "Root Entry/big"), big)
  cut <- bytes[seq_len(length(bytes) - 512 + 100)]
  path <- withr::local_tempfile(fileext = ".cfb")
  writeBin(cut, path)
  for (x in list(cut, path)) {
    z <- archive_open(x)
    calls <- 0
    err <- expect_error(
      archive_stream(z, "Root Entry/big",
                     function(chunk) calls <<- calls + 1, chunk_size = 1),
      class = "zuarchive_error_malformed"
    )
    expect_identical(err$delivered, 0)
    expect_identical(calls, 0)
  }
})

test_that("a callback error stops the stream; the handle reads again at once", {
  z <- archive_open(cfb_fixture("v3-tree.cfb"))
  whole <- archive_read(z, "Root Entry/WordDocument")
  seen <- 0
  expect_error(
    archive_stream(z, "Root Entry/WordDocument", function(chunk) {
      seen <<- seen + 1
      if (seen == 2) stop("callback failed")
    }, chunk_size = 1000),
    "callback failed",
    class = "simpleError"
  )
  expect_identical(seen, 2)
  expect_identical(archive_read(z, "Root Entry/WordDocument"), whole)
  expect_identical(stream_all(z, "Root Entry/WordDocument", 1000)$bytes, whole)
})

test_that("archive_extract() refuses a Compound File, writing nothing", {
  exdir <- withr::local_tempdir()
  for (x in list(cfb_fixture("v3-tree.cfb"),
                 archive_open(cfb_fixture("v3-tree.cfb")))) {
    expect_error(archive_extract(x, exdir), class = "zuarchive_error_format")
  }
  expect_identical(list.files(exdir, all.files = TRUE, no.. = TRUE),
                   character(0))
})

test_that("the corpus files detect as cfb, by path and by bytes", {
  for (path in cfb_corpus()) {
    expect_identical(archive_format(path), "cfb", info = path)
    expect_identical(archive_format(read_bytes(path)), "cfb", info = path)
  }
})

test_that("a stream must end inside the mini stream's declared size", {
  # "a" takes mini sectors 0-4 (300 bytes), "b" 5-8 (200 bytes), so b ends
  # at byte 520 of the mini stream, inside its last 64-byte mini sector.
  # The root entry's size, the mini stream's ([MS-CFB] 2.6.2), straddles
  # that end: 519 leaves b's last byte outside it, which olefile refuses
  # too; 520 and 521 hold it.
  python <- olefile_python()
  a <- as.raw(rep(1:100, 3))
  b <- as.raw(rep(200:201, 100))
  bytes <- cfb_build(list(a = a, b = b))
  root <- cfb_entry_at(bytes, "Root Entry")
  for (size in 519:521) {
    cut <- cfb_put32(bytes, root + 0x78, size)
    z <- archive_open(cut)
    expect_identical(archive_read(z, "Root Entry/a"), a, info = size)
    path <- withr::local_tempfile(fileext = ".cfb")
    writeBin(cut, path)
    want <- olefile_read(path, python)
    if (size < 520) {
      expect_error(archive_read(z, "Root Entry/b"),
                   class = "zuarchive_error_malformed", info = size)
      expect_null(want$data[[which(want$name == "Root Entry/b")]])
    } else {
      expect_identical(archive_read(z, "Root Entry/b"), b, info = size)
      expect_identical(want$data[[which(want$name == "Root Entry/b")]], b)
    }
  }
})

test_that("the 4096-byte cutoff and the 64-byte name field straddle as olefile reads them", {
  # [MS-CFB] 2.6.3: a stream under 4096 bytes lives in the mini stream, one
  # of 4096 or more in regular sectors; the builder lays each where the
  # specification says, so a reader that picks the wrong side reads
  # another stream's bytes. 2.6.1: a name fills at most 64 bytes, its
  # UTF-16 terminator included, so 31 characters is the longest.
  python <- olefile_python()
  withr::local_seed(4096)
  rnd <- function(n) as.raw(sample.int(256, n, replace = TRUE) - 1L)
  long <- strrep("n", 31)
  tree <- list(rnd(4095), rnd(4096), rnd(4097), rnd(5))
  names(tree) <- c("s4095", "s4096", "s4097", long)
  for (v in 3:4) {
    bytes <- cfb_build(tree, version = v)
    z <- archive_open(bytes)
    for (n in names(tree)) {
      got <- archive_read(z, paste0("Root Entry/", n))
      expect_identical(got, tree[[n]], info = paste(v, n))
    }
    path <- withr::local_tempfile(fileext = ".cfb")
    writeBin(bytes, path)
    want <- olefile_read(path, python)
    sorted <- sort(names(tree), method = "radix")
    expect_identical(want$name, paste0("Root Entry/", sorted), info = v)
    expect_identical(want$data, unname(tree[sorted]), info = v)
    # The name length field: 64 bytes is the 31 characters above; 66 is
    # past the field.
    at <- cfb_entry_at(bytes, long)
    expect_identical(cfb_le32(bytes, at + 0x40) %% 65536, 64)
    bytes[at + 0x40 + 1:2] <- as.raw(c(66, 0))
    expect_error(archive_list(archive_open(bytes)),
                 class = "zuarchive_error_malformed", info = v)
  }
})
