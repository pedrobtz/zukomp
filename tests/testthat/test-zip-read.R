# ZIP read (roadmap Stage 2): archive_list(), archive_read() and
# archive_stream() against Go's archive/zip corpus and its expected values
# (helper-gocorpus.R), and against the zip package as a second reader
# (differential), with the deliberate differences design section 7 lists.

test_that("every member of Go's corpus lists and reads as Go's reader_test.go says", {
  expected <- go_expected()
  for (file in names(expected)) {
    want <- expected[[file]]
    z <- open_zip(go_dir(file))
    got <- archive_list(z)
    info <- file
    expect_identical(got$name, vapply(want, `[[`, "", "name"), info = info)
    expect_identical(got$type, vapply(want, `[[`, "", "type"), info = info)
    want_mtime <- vapply(want, function(m) as.numeric(m$mtime), 0)
    # Go keeps nanoseconds; a double holds these to well under a
    # microsecond.
    expect_true(
      all(abs(as.numeric(got$mtime) - want_mtime) < 1e-6),
      info = info
    )
    expect_identical(attr(got$mtime, "tzone"), "UTC", info = info)
    for (i in seq_along(want)) {
      expect_identical(
        archive_read(z, want[[i]]$name),
        want[[i]]$content,
        info = paste(file, want[[i]]$name)
      )
      expect_identical(
        got$size[i],
        as.double(length(want[[i]]$content)),
        info = paste(file, want[[i]]$name)
      )
      expect_identical(
        stream_all(z, want[[i]]$name, 7)$bytes,
        want[[i]]$content,
        info = paste(file, want[[i]]$name)
      )
    }
  }
})

test_that("the corpus files Go refuses or does not check do what design section 7 lists", {
  for (file in names(go_other)) {
    z <- open_zip(go_dir(file))
    if (go_other[[file]] == "read") {
      got <- archive_list(z)
      expect_gt(nrow(got), 0)
      expect_length(read_all(z), nrow(got))
    } else {
      expect_error(
        archive_list(z),
        class = paste0("zuarchive_error_", go_other[[file]]),
        info = file
      )
    }
  }
  # comment-truncated.zip: the last end record, one member "FILE" of one
  # byte, as the zip package reads it.
  z <- open_zip(go_dir("comment-truncated.zip"))
  expect_identical(archive_list(z)$name, "FILE")
})

test_that("every corpus file lists and reads as the zip package does", {
  skip_if_not_installed("zip")
  files <- c(
    go_dir(go_zip_files()),
    fixture("zip-one.zip"),
    fixture("zip-empty.zip")
  )
  for (path in files) {
    info <- basename(path)
    theirs <- tryCatch(zip::zip_list(path), error = function(e) NULL)
    ours <- tryCatch(
      archive_list(open_zip(path)),
      zuarchive_error = function(e) NULL
    )
    # Both read it, or both refuse it.
    expect_identical(is.null(ours), is.null(theirs), info = info)
    if (is.null(ours) || is.null(theirs)) {
      next
    }
    if (basename(path) == "utf8-osx.zip") {
      # The one listed difference: a valid UTF-8 name without the UTF-8
      # flag is UTF-8 here, code page 437 there (design section 5).
      expect_identical(ours$name, "\u4e16\u754c")
      expect_identical(theirs$filename, "\u03a3\u2555\u00fb\u03c4\u00f2\u00ee")
    } else {
      expect_identical(ours$name, theirs$filename, info = info)
    }
    expect_identical(
      ours$size,
      as.double(theirs$uncompressed_size),
      info = info
    )
    expect_identical(
      ours$compressed,
      as.double(theirs$compressed_size),
      info = info
    )
    expect_identical(ours$type, theirs$type, info = info)
    expect_identical(ours$encrypted, theirs$encryption != "none", info = info)

    # The bytes, through zip::unzip() into a fresh directory.
    # Not extracted: utf8-osx.zip, whose name differs; dupdir.zip, which
    # zip::unzip() cannot extract (a file a/b and a directory a/b/), and
    # whose bytes Go's expectations above cover.
    if (basename(path) %in% c("utf8-osx.zip", "dupdir.zip", "zip-empty.zip")) {
      next
    }
    exdir <- withr::local_tempdir()
    zip::unzip(path, exdir = exdir)
    z <- open_zip(path)
    for (i in which(ours$type == "file")) {
      on_disk <- file.path(exdir, ours$name[i])
      expect_identical(
        archive_read(z, ours$name[i]),
        read_bytes(on_disk),
        info = paste(info, ours$name[i])
      )
    }
  }
})

test_that("a path and its bytes give the same listing, bytes and refusals", {
  files <- c(
    go_dir(go_zip_files()),
    list.files(test_path("fixtures", "hostile"), full.names = TRUE),
    fixture("zip-one.zip"),
    fixture("zip-empty.zip")
  )
  outcome <- function(x) {
    tryCatch(
      {
        z <- open_zip(x)
        l <- archive_list(z)
        list(
          l,
          lapply(l$name, function(n) {
            tryCatch(archive_read(z, n), zuarchive_error = function(e) {
              class(e)[1]
            })
          })
        )
      },
      zuarchive_error = function(e) class(e)[1]
    )
  }
  for (path in files) {
    expect_identical(
      outcome(read_bytes(path)),
      outcome(path),
      info = basename(path)
    )
  }
})

test_that("mtime is the same in every session time zone", {
  files <- go_dir(c("test.zip", "time-win7.zip", "winxp.zip", "time-7zip.zip"))
  in_zone <- function(tz) {
    withr::local_timezone(tz)
    lapply(files, function(f) archive_list(open_zip(f))$mtime)
  }
  utc <- in_zone("UTC")
  expect_identical(in_zone("America/Los_Angeles"), utc)
  expect_identical(in_zone("Asia/Kolkata"), utc)
  # time-win7.zip carries no UTC extra field: its MS-DOS clock time,
  # 2017-10-31 21:11:58, read as UTC (design section 5).
  expect_identical(
    format(utc[[2]], "%Y-%m-%d %H:%M:%S", tz = "UTC"),
    "2017-10-31 21:11:58"
  )
})

test_that("an MS-DOS date carries over out-of-range fields as Go does", {
  # 0/0 is 1980-00-00 00:00, which is 1979-11-30 (go-with-datadesc-sig.zip
  # above); month 13 is January of the next year; day 0 the month's eve.
  cases <- list(
    list(date = 0, time = 0, want = "1979-11-30 00:00:00"),
    list(
      date = (2020 - 1980) * 512 + 13 * 32 + 1,
      time = 0,
      want = "2021-01-01 00:00:00"
    ),
    list(
      date = (2020 - 1980) * 512 + 3 * 32 + 0,
      time = 0,
      want = "2020-02-29 00:00:00"
    ),
    list(
      date = (2020 - 1980) * 512 + 2 * 32 + 30,
      time = 0,
      want = "2020-03-01 00:00:00"
    ),
    list(
      date = (2107 - 1980) * 512 + 12 * 32 + 31,
      time = 23 * 2048 + 59 * 32 + 29,
      want = "2107-12-31 23:59:58"
    ),
    list(
      date = (2001 - 1980) * 512 + 1 * 32 + 1,
      time = 24 * 2048 + 60 * 32 + 30,
      want = "2001-01-02 01:01:00"
    )
  )
  for (case in cases) {
    m <- zip_member("t", raw(0), dos_date = case$date, dos_time = case$time)
    got <- archive_list(archive_open(zip_build(list(m))))$mtime
    expect_identical(format(got, "%Y-%m-%d %H:%M:%S", tz = "UTC"), case$want)
  }
})

test_that("the extended timestamp, NTFS and Unix extra fields set mtime, the last one winning", {
  ext <- function(secs) c(le16(0x5455), le16(5), as.raw(1), le32(secs))
  ntfs <- function(ticks_hi, ticks_lo) {
    c(
      le16(0x000a),
      le16(32),
      le32(0),
      le16(1),
      le16(24),
      le32(ticks_lo),
      le32(ticks_hi),
      raw(16)
    )
  }
  unix <- function(secs) c(le16(0x5855), le16(8), le32(0), le32(secs))
  mtime_of <- function(extra) {
    m <- zip_member("t", raw(0), extra = extra)
    as.numeric(archive_list(archive_open(zip_build(list(m))))$mtime)
  }
  expect_identical(mtime_of(ext(1e9)), 1e9)
  # Unsigned, as Go reads it: past 2038.
  expect_identical(mtime_of(ext(3e9)), 3e9)
  expect_identical(mtime_of(unix(123456789)), 123456789)
  # 2000-01-01 00:00:00.5 UTC in 100 ns ticks since 1601.
  ticks <- (946684800 + 11644473600) * 1e7 + 5e6
  expect_identical(mtime_of(ntfs(ticks %/% 2^32, ticks %% 2^32)), 946684800.5)
  expect_identical(mtime_of(c(ext(1e9), unix(2e9))), 2e9)
  expect_identical(mtime_of(c(unix(2e9), ext(1e9))), 1e9)
  # A flags byte without bit 0 carries no mtime: the MS-DOS time stands.
  dos <- mtime_of(raw(0))
  expect_identical(
    mtime_of(c(le16(0x5455), le16(5), as.raw(2), le32(1e9))),
    dos
  )
  # A field cut short is ignored, and so is everything after it.
  expect_identical(
    mtime_of(c(le16(0x5455), le16(9), as.raw(1), le32(1e9))),
    dos
  )
})

test_that("archive_stream() in any chunk size gives the bytes archive_read() gives", {
  data <- charToRaw(strrep("zuarchive stream test ", 20))
  members <- list(
    zip_member("s.txt", data),
    zip_member("d.txt", data, "deflate")
  )
  z <- archive_open(zip_build(members))
  n <- length(data)
  for (name in c("s.txt", "d.txt")) {
    for (size in c(1:9, n - 1, n, n + 1, 65536, .Machine$integer.max)) {
      got <- stream_all(z, name, size)
      expect_identical(got$bytes, data, info = paste(name, size))
      expect_identical(got$n, as.double(n))
      # Every chunk is chunk_size bytes, the last one excepted.
      k <- length(got$lengths)
      expect_true(all(got$lengths[-k] == size), info = paste(name, size))
      expect_true(got$lengths[k] >= 1 && got$lengths[k] <= size)
    }
  }
  # A member of no bytes calls the callback never, and returns 0.
  z0 <- archive_open(zip_build(list(zip_member("empty", raw(0)))))
  got <- stream_all(z0, "empty", 10)
  expect_identical(got$lengths, integer(0))
  expect_identical(got$n, 0)
  expect_invisible(archive_stream(z0, "empty", function(chunk) NULL))
})

test_that("a member larger than the inflate window streams and reads whole", {
  # 200 000 bytes of DEFLATE output passes the 32 KiB ring several times.
  withr::local_seed(20261202)
  data <- as.raw(sample(c(0:9, 0:9, 65:90), 200000, replace = TRUE))
  z <- archive_open(zip_build(list(zip_member("big", data, "deflate"))))
  expect_identical(archive_read(z, "big"), data)
  expect_identical(stream_all(z, "big", 4093)$bytes, data)
})

test_that("a flipped byte raises zuarchive_error_crc, archive_read() returns nothing, archive_stream() says what it delivered", {
  data <- charToRaw(strrep("zuarchive crc test ", 10))
  stored <- zip_member("s.txt", data)
  deflated <- zip_member("d.txt", data, "deflate")
  # The stored member: one byte of its data flipped.
  bytes <- zip_build(list(stored, deflated))
  at <- zip_payload_at(list(stored, deflated), 1) + 5
  bytes[at] <- xor(bytes[at], as.raw(0x20))
  # The DEFLATE member: one byte of its CRC-32 flipped, in both headers.
  deflated_bad <- deflated
  deflated_bad$crc <- bitwXor(as.integer(deflated$crc %% 256), 1L) +
    deflated$crc -
    deflated$crc %% 256
  deflated_bad$local_crc <- deflated_bad$crc
  bytes2 <- zip_build(list(stored, deflated_bad))

  for (case in list(list(bytes, "s.txt"), list(bytes2, "d.txt"))) {
    z <- archive_open(case[[1]])
    out <- "untouched"
    err <- expect_error(
      out <- archive_read(z, case[[2]]),
      class = "zuarchive_error_crc"
    )
    expect_identical(out, "untouched")
    expect_identical(err$member, case[[2]])
    received <- list()
    err <- expect_error(
      archive_stream(
        z,
        case[[2]],
        function(chunk) received[[length(received) + 1L]] <<- chunk,
        chunk_size = 16
      ),
      class = "zuarchive_error_crc"
    )
    # The CRC is known only at the end: every byte was handed over, and
    # the condition says so.
    expect_identical(err$delivered, as.double(length(data)))
    expect_identical(sum(lengths(received)), length(data))
  }
  # The other member of each archive reads fine.
  expect_identical(archive_read(archive_open(bytes), "d.txt"), data)
  expect_identical(archive_read(archive_open(bytes2), "s.txt"), data)
})

test_that("every flip of a DEFLATE member's data is caught or harmless", {
  data <- charToRaw(strrep("zuarchive flip ", 30))
  members <- list(zip_member("d.txt", data, "deflate"))
  good <- zip_build(members)
  from <- zip_payload_at(members, 1)
  for (at in from:(from + length(members[[1]]$payload) - 1)) {
    bad <- good
    bad[at] <- xor(bad[at], as.raw(0x10))
    got <- tryCatch(
      archive_read(archive_open(bad), "d.txt"),
      zuarchive_error = function(e) class(e)[1]
    )
    # Never other bytes than the member's: refused with a class, or (a
    # flip in bits DEFLATE ignores) read right.
    if (is.raw(got)) {
      expect_identical(got, data, info = at)
    } else {
      expect_true(
        got %in% c("zuarchive_error_crc", "zuarchive_error_malformed"),
        info = at
      )
    }
  }
})

test_that("every truncation of a ZIP is refused with a class, or loses only the comment", {
  outcome <- function(bytes) {
    z <- open_zip(bytes)
    l <- archive_list(z)
    list(l, read_all(z, l$name))
  }
  for (file in c(fixture("zip-one.zip"), go_dir("test.zip"))) {
    bytes <- read_bytes(file)
    whole <- outcome(bytes)
    # test.zip ends with a 26-byte archive comment; a cut inside it leaves
    # every member intact, and miniz reads the record whose comment runs
    # past the end (Go's issue 66869 refuses it instead).
    comment <- if (basename(file) == "test.zip") 26L else 0L
    # One expectation per file over a record per cut, so that testthat's
    # per-expectation cost does not dominate the run under valgrind (#12).
    got_cut <- want_cut <- list()
    for (n in 0:(length(bytes) - 1L)) {
      key <- as.character(n)
      got <- tryCatch(
        outcome(bytes[seq_len(n)]),
        zuarchive_error = function(e) e
      )
      if (n >= length(bytes) - comment) {
        got_cut[[key]] <- got
        want_cut[[key]] <- whole
      } else {
        got_cut[[key]] <- inherits(got, "zuarchive_error_malformed")
        want_cut[[key]] <- TRUE
      }
    }
    expect_identical(got_cut, want_cut, info = basename(file))
  }
})

test_that("every single-byte flip of a ZIP is read right or refused with a class", {
  bytes <- read_bytes(fixture("zip-one.zip"))
  want <- archive_read(open_zip(bytes), "hello.txt")
  expect_identical(want, charToRaw("zuarchive fixture\n"))
  for (at in seq_along(bytes)) {
    bad <- bytes
    bad[at] <- xor(bad[at], as.raw(0xff))
    got <- tryCatch(
      {
        z <- open_zip(bad)
        l <- archive_list(z)
        if ("hello.txt" %in% l$name) archive_read(z, "hello.txt") else "renamed"
      },
      zuarchive_error = function(e) "refused"
    )
    if (is.raw(got)) {
      expect_identical(got, want, info = at)
    } else {
      expect_true(got %in% c("refused", "renamed"), info = at)
    }
  }
})

test_that("an empty archive lists as a data frame of no rows with every column", {
  got <- archive_list(open_zip(fixture("zip-empty.zip")))
  expect_s3_class(got, "data.frame")
  expect_identical(nrow(got), 0L)
  expect_identical(
    names(got),
    c("name", "size", "compressed", "method", "mtime", "type", "encrypted")
  )
  expect_identical(
    vapply(got, function(x) class(x)[1], ""),
    c(
      name = "character",
      size = "numeric",
      compressed = "numeric",
      method = "character",
      mtime = "POSIXct",
      type = "character",
      encrypted = "logical"
    )
  )
})

test_that("methods are named from APPNOTE.TXT 4.4.5, unknown ones by number", {
  codes <- c(0, 8, 9, 12, 14, 93, 95, 98, 99, 42)
  members <- lapply(seq_along(codes), function(i) {
    zip_member(paste0("m", i), charToRaw("x"), method = codes[i])
  })
  got <- archive_list(archive_open(zip_build(members)))
  expect_identical(
    got$method,
    c(
      "stored",
      "deflate",
      "deflate64",
      "bzip2",
      "lzma",
      "zstd",
      "xz",
      "ppmd",
      "aes",
      "method 42"
    )
  )
  expect_identical(got$encrypted, codes == 99)
  # Every method but stored, DEFLATE and zstd is refused on read, AES as
  # encrypted, the others as a format zuarchive does not read; zstd is
  # read (Stage 6), and "x" is no zstd frame.
  z <- archive_open(zip_build(members))
  for (i in seq_along(codes)[-(1:2)]) {
    expect_error(
      archive_read(z, paste0("m", i)),
      class = if (codes[i] == 99) {
        "zuarchive_error_encrypted"
      } else if (codes[i] == 93) {
        "zuarchive_error_malformed"
      } else {
        "zuarchive_error_format"
      }
    )
  }
  expect_identical(archive_read(z, "m1"), charToRaw("x"))
})

test_that("types follow the host's mode bits and a trailing slash", {
  unix_mode <- function(mode) strtoi(mode, 8L) * 65536
  members <- list(
    zip_member(
      "link",
      charToRaw("target"),
      made_by = 0x0314,
      external = unix_mode("120777")
    ),
    zip_member("d", raw(0), made_by = 0x0314, external = unix_mode("040755")),
    zip_member("f", raw(0), made_by = 0x0314, external = unix_mode("100644")),
    zip_member("dosdir", raw(0), made_by = 0x0014, external = 0x10),
    zip_member("ntfsdir", raw(0), made_by = 0x0b14, external = 0x10),
    # The MS-DOS attribute means nothing for a Unix host.
    zip_member("unixattr", raw(0), made_by = 0x0314, external = 0x10),
    zip_member("slash/", raw(0))
  )
  got <- archive_list(archive_open(zip_build(members)))
  expect_identical(
    got$type,
    c(
      "symlink",
      "directory",
      "file",
      "directory",
      "directory",
      "file",
      "directory"
    )
  )
  # A symlink's bytes are its target, as stored.
  expect_identical(
    archive_read(archive_open(zip_build(members)), "link"),
    charToRaw("target")
  )
})

test_that("names: UTF-8 when well-formed, code page 437 otherwise, as the zip package reads them", {
  skip_if_not_installed("zip")
  # Every byte from 0x80 up, flag unset: not UTF-8, so code page 437.
  high <- as.raw(0x80:0xff)
  ascii <- charToRaw("plain.txt")
  utf8 <- charToRaw(enc2utf8("caf\u00e9 \u4e16\u754c.txt"))
  bytes <- zip_build(list(
    zip_member(high, charToRaw("1")),
    zip_member(ascii, charToRaw("2")),
    zip_member(utf8, charToRaw("3"), flags = 0x0800)
  ))
  path <- withr::local_tempfile(fileext = ".zip")
  writeBin(bytes, path)
  ours <- archive_list(archive_open(path))$name
  expect_identical(ours, zip::zip_list(path)$filename)
  expect_identical(Encoding(ours[c(1, 3)]), c("UTF-8", "UTF-8"))
  expect_identical(ours[3], "caf\u00e9 \u4e16\u754c.txt")
  # Each name finds its member.
  z <- archive_open(path)
  expect_identical(
    vapply(ours, function(n) rawToChar(archive_read(z, n)), ""),
    setNames(c("1", "2", "3"), ours)
  )
})

test_that("a name arrives as given whatever its declared encoding", {
  name <- "caf\u00e9.txt"
  z <- archive_open(zip_build(list(zip_member(
    name,
    charToRaw("ok"),
    flags = 0x0800
  ))))
  latin1 <- iconv(name, "UTF-8", "latin1")
  expect_identical(Encoding(latin1), "latin1")
  expect_identical(archive_read(z, latin1), charToRaw("ok"))
  expect_identical(archive_read(z, enc2utf8(name)), charToRaw("ok"))
  # Decomposed (e + combining acute) is another name: no normalisation.
  expect_error(
    archive_read(z, "cafe\u0301.txt"),
    class = "zuarchive_error_not_found"
  )
  # Case and separators are compared exactly too.
  expect_error(
    archive_read(z, "CAF\u00c9.txt"),
    class = "zuarchive_error_not_found"
  )
})

test_that("a repeated name lists twice and reads as neither", {
  z <- archive_open(fixture("hostile/duplicate.zip"))
  expect_identical(archive_list(z)$name, c("a.txt", "a.txt"))
  err <- expect_error(
    archive_read(z, "a.txt"),
    class = "zuarchive_error_malformed"
  )
  expect_identical(err$member, "a.txt")
  expect_error(
    archive_stream(z, "a.txt", function(x) NULL),
    class = "zuarchive_error_malformed"
  )
})

test_that("a missing member raises zuarchive_error_not_found naming it", {
  z <- open_zip(fixture("zip-one.zip"))
  err <- expect_error(
    archive_read(z, "nope.txt"),
    class = "zuarchive_error_not_found"
  )
  expect_identical(err$member, "nope.txt")
  expect_match(conditionMessage(err), "nope.txt", fixed = TRUE)
  expect_error(
    archive_stream(z, "hello.txt/", function(x) NULL),
    class = "zuarchive_error_not_found"
  )
})

test_that("as = \"text\" returns UTF-8 text byte for byte, and refuses what is not", {
  bom <- as.raw(c(0xef, 0xbb, 0xbf))
  members <- list(
    zip_member("ascii", charToRaw("hello\n")),
    zip_member("utf8", charToRaw(enc2utf8("caf\u00e9 \u4e16\u754c"))),
    zip_member("bom", c(bom, charToRaw("x"))),
    zip_member("latin1", as.raw(c(0x63, 0x61, 0x66, 0xe9))),
    zip_member("nul", as.raw(c(0x61, 0x00, 0x62))),
    zip_member("empty", raw(0))
  )
  z <- archive_open(zip_build(members))
  expect_identical(archive_read(z, "ascii", as = "text"), "hello\n")
  got <- archive_read(z, "utf8", as = "text")
  expect_identical(got, "caf\u00e9 \u4e16\u754c")
  expect_identical(Encoding(got), "UTF-8")
  # The byte order mark is kept.
  expect_identical(
    charToRaw(archive_read(z, "bom", as = "text")),
    c(bom, charToRaw("x"))
  )
  expect_identical(archive_read(z, "empty", as = "text"), "")
  expect_error(
    archive_read(z, "latin1", as = "text"),
    class = "zuarchive_error_format"
  )
  expect_error(
    archive_read(z, "nul", as = "text"),
    class = "zuarchive_error_format"
  )
  # The same in a C locale and a hostile session.
  withr::local_locale(c(LC_CTYPE = "C"))
  withr::local_options(OutDec = ",", scipen = -5, digits = 3)
  expect_identical(
    charToRaw(archive_read(z, "utf8", as = "text")),
    charToRaw(enc2utf8("caf\u00e9 \u4e16\u754c"))
  )
})

test_that("the listing is the same in a hostile session", {
  z <- open_zip(go_dir("test.zip"))
  plain <- archive_list(z)
  withr::local_options(OutDec = ",", scipen = -5, digits = 3)
  withr::local_locale(c(LC_CTYPE = "C", LC_NUMERIC = "C"))
  expect_identical(archive_list(z), plain)
  expect_identical(plain$size, c(26, 785))
})

test_that("archive_list(), archive_read() and archive_stream() refuse what is not a ZIP handle", {
  readers <- list(
    function(z) archive_list(z),
    function(z) archive_read(z, "a"),
    function(z) archive_stream(z, "a", function(x) NULL)
  )
  for (reader in readers) {
    for (bad in list(
      fixture("zip-one.zip"),
      read_bytes(fixture("zip-one.zip")),
      NULL,
      1,
      list()
    )) {
      err <- expect_error(reader(bad), class = "zuarchive_error")
      expect_identical(class(err), c("zuarchive_error", "error", "condition"))
    }
    released <- archive_open(fixture("zip-one.zip"))
    handle_release(released)
    expect_error(reader(released), class = "zuarchive_error")
    # tar and Compound File handles are read (Stages 4 and 5): a header
    # alone is a malformed Compound File.
    expect_error(
      reader(archive_open(fixture("cfb-header.cfb"))),
      class = "zuarchive_error_malformed"
    )
  }
})

test_that("name must be a single non-empty string", {
  z <- open_zip(fixture("zip-one.zip"))
  bad <- list(
    NA_character_,
    character(0),
    "",
    c("hello.txt", "hello.txt"),
    1,
    NULL,
    factor("hello.txt"),
    list("hello.txt"),
    NA
  )
  for (name in bad) {
    expect_error(archive_read(z, name), class = "zuarchive_error_path")
    expect_error(
      archive_stream(z, name, function(x) NULL),
      class = "zuarchive_error_path"
    )
  }
})

test_that("as must be \"raw\" or \"text\"", {
  z <- open_zip(fixture("zip-one.zip"))
  for (as in list(
    NA_character_,
    "TEXT",
    "r",
    c("raw", "text"),
    character(0),
    1,
    NULL,
    TRUE
  )) {
    expect_error(
      archive_read(z, "hello.txt", as = as),
      class = "zuarchive_error_format"
    )
  }
})

test_that("chunk_size is a whole number from 1 to .Machine$integer.max", {
  z <- open_zip(fixture("zip-one.zip"))
  bad <- list(
    NA,
    NA_real_,
    NaN,
    0,
    -1,
    1.5,
    Inf,
    -Inf,
    .Machine$integer.max + 1,
    "1",
    c(1, 2),
    numeric(0),
    NULL,
    TRUE
  )
  for (size in bad) {
    err <- expect_error(
      archive_stream(z, "hello.txt", function(x) NULL, chunk_size = size),
      class = "zuarchive_error_limit"
    )
    expect_identical(err$limit, "chunk_size")
  }
  expect_identical(
    archive_stream(z, "hello.txt", function(x) NULL, chunk_size = 1L),
    18
  )
  expect_identical(
    archive_stream(
      z,
      "hello.txt",
      function(x) NULL,
      chunk_size = .Machine$integer.max
    ),
    18
  )
})

test_that("callback must be a function", {
  z <- open_zip(fixture("zip-one.zip"))
  for (cb in list("print", NULL, 1, list(print))) {
    err <- expect_error(
      archive_stream(z, "hello.txt", cb),
      class = "zuarchive_error"
    )
    expect_identical(class(err), c("zuarchive_error", "error", "condition"))
  }
  # A primitive is a function too.
  expect_silent(archive_stream(z, "hello.txt", invisible))
})
