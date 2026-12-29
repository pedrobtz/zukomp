# archive_write() for ZIP (roadmap Stage 3; design sections 2 and 5). The
# oracle is what other readers make of the bytes: utils::unzip(),
# zip::unzip() and zip::zip_list(), and, where they are installed (the
# coverage job installs and requires them), Info-ZIP's unzip and bsdtar;
# plus the fields APPNOTE.TXT says the bytes hold (zip_layout(), written
# from the specification, not from zuarchive's reader), and committed
# SHA-256 sums of archives that must never change.

test_that("every member is read back by utils::unzip() and zip::unzip(), bytes compared", {
  skip_if_not_installed("zip")
  corpus <- write_corpus()
  dir <- withr::local_tempdir()
  files <- member_files(dir, corpus)
  for (compression in c("deflate", "stored")) {
    out <- file.path(dir, paste0(compression, ".zip"))
    expect_identical(
      archive_write(out, files, names = names(corpus), compression = compression),
      out
    )
    info <- compression

    # The reference writer's reader.
    listed <- zip::zip_list(out)
    expect_identical(enc2utf8(listed$filename), names(corpus), info = info)
    expect_equal(listed$uncompressed_size, unname(lengths(corpus)), info = info)
    ex <- file.path(dir, paste0("zip-", compression))
    zip::unzip(out, exdir = ex)
    for (i in seq_along(corpus)) {
      expect_identical(
        read_bytes(file.path(ex, names(corpus)[[i]])),
        corpus[[i]],
        info = paste(info, names(corpus)[[i]])
      )
    }

    # R's own (minizip, via utils:::unzip, "internal").
    ex <- file.path(dir, paste0("utils-", compression))
    utils::unzip(out, exdir = ex, unzip = "internal")
    for (i in seq_along(corpus)) {
      expect_identical(
        read_bytes(file.path(ex, names(corpus)[[i]])),
        corpus[[i]],
        info = paste(info, "utils", names(corpus)[[i]])
      )
    }

    # zuarchive's own reader, the round trip.
    z <- archive_open(out)
    expect_identical(archive_list(z)$name, names(corpus), info = info)
    expect_identical(unname(read_all(z)), unname(corpus), info = info)
  }
})

test_that("Info-ZIP's unzip tests and prints every member as written", {
  unzip <- system_tool("unzip")
  corpus <- write_corpus()
  # A build without UNICODE_SUPPORT (macOS's) ignores the UTF-8 flag and
  # reads names as code page 437, so it cannot name the non-ASCII members;
  # Linux's builds have it (unzip -v lists it).
  ascii_only <- !any(grepl("UNICODE_SUPPORT", system2(unzip, "-v", stdout = TRUE)))
  # Rtools' unzip.exe exits 11 ("no matching files") when -p names a
  # non-ASCII member (the Windows legs, 2026-12-02): the name does not
  # reach it as the UTF-8 the archive holds. That is the tool, not the
  # archive: zip::unzip() and bsdtar read those members on Windows too
  # (the tests above and below), and `unzip -t` still tests them here.
  windows <- .Platform$OS.type == "windows"
  not_printed <- character(0)
  dir <- withr::local_tempdir()
  files <- member_files(dir, corpus)
  for (compression in c("deflate", "stored")) {
    out <- file.path(dir, paste0(compression, ".zip"))
    archive_write(out, files, names = names(corpus), compression = compression)
    test <- suppressWarnings(system2(unzip, c("-t", shQuote(out)), stdout = TRUE, stderr = TRUE))
    # The output names members in whatever unzip made of them: bytes.
    shown <- iconv(paste(test, collapse = "\n"), "", "ASCII", sub = "?")
    expect_null(attr(test, "status"), info = shown)
    expect_true(any(grepl("No errors detected", test, useBytes = TRUE)), info = shown)
    for (i in seq_along(corpus)) {
      name <- names(corpus)[[i]]
      if (ascii_only && !all(charToRaw(name) < as.raw(0x80))) {
        next
      }
      if (windows && !all(charToRaw(name) < as.raw(0x80))) {
        not_printed <- union(not_printed, name)
        next
      }
      # -p prints the member's bytes; the name is a wildcard pattern to
      # unzip, so [ and * would need escaping (none here).
      expect_identical(
        tool_bytes(unzip, c("-p", shQuote(out), shQuote(name))),
        corpus[[i]],
        info = paste(compression, name)
      )
    }
  }
  if (length(not_printed) > 0L) {
    skip(sprintf(
      "Rtools' unzip.exe cannot name non-ASCII members with -p (%d not printed); zip::unzip() and bsdtar read them",
      length(not_printed)
    ))
  }
})

test_that("bsdtar lists and extracts every member as written", {
  bsdtar <- system_tool("bsdtar")
  corpus <- write_corpus()
  dir <- withr::local_tempdir()
  files <- member_files(dir, corpus)
  for (compression in c("deflate", "stored")) {
    out <- file.path(dir, paste0(compression, ".zip"))
    archive_write(out, files, names = names(corpus), compression = compression)
    listed <- system2(bsdtar, c("-tf", shQuote(out)), stdout = TRUE)
    Encoding(listed) <- "UTF-8"
    if (identical(Sys.info()[["sysname"]], "Darwin")) {
      # macOS's libarchive reports names decomposed (NFD), as HFS+ stored
      # them; its iconv composes them again.
      listed <- iconv(listed, "UTF-8-MAC", "UTF-8")
    }
    expect_identical(listed, names(corpus), info = compression)
    ex <- file.path(dir, paste0("bsdtar-", compression))
    dir.create(ex)
    expect_identical(system2(bsdtar, c("-xf", shQuote(out), "-C", shQuote(ex))), 0L)
    for (i in seq_along(corpus)) {
      expect_identical(
        read_bytes(file.path(ex, names(corpus)[[i]])),
        corpus[[i]],
        info = paste(compression, names(corpus)[[i]])
      )
    }
  }
})

test_that("an archive with no members is the end record alone, and reads as empty", {
  skip_if_not_installed("zip")
  dir <- withr::local_tempdir()
  out <- file.path(dir, "empty.zip")
  archive_write(out, character(0))
  # APPNOTE.TXT 4.3.16: the signature and eighteen zero bytes.
  expect_identical(read_bytes(out), c(magic$zip_eocd, raw(18)))
  expect_identical(nrow(archive_list(archive_open(out))), 0L)
  expect_identical(nrow(zip::zip_list(out)), 0L)
})

test_that("members are written in the order given, with the methods asked for", {
  skip_if_not_installed("zip")
  dir <- withr::local_tempdir()
  data <- list(charToRaw(strrep("z", 500)), raw(0), as.raw(1:3), charToRaw(strrep("a", 500)))
  files <- member_files(dir, data)
  order <- c("z.txt", "empty", "m/three", "a.txt")
  for (compression in c("deflate", "stored")) {
    out <- file.path(dir, paste0(compression, ".zip"))
    archive_write(out, files, names = order, compression = compression)
    lay <- zip_layout(read_bytes(out))
    expect_identical(vapply(lay$entries, `[[`, "", "name"), order)
    expect_identical(zip::zip_list(out)$filename, order)
    methods <- vapply(lay$entries, `[[`, 0, "method")
    # APPNOTE.TXT 4.4.5: 0 stored, 8 DEFLATE. Empty and three-byte members
    # are stored whatever was asked.
    expect_identical(
      methods,
      if (compression == "deflate") c(8, 0, 0, 8) else c(0, 0, 0, 0)
    )
    expect_identical(
      archive_list(archive_open(out))$method,
      ifelse(methods == 8, "deflate", "stored")
    )
  }
})

test_that("no field depends on the host: no extra fields, no attributes, no data descriptors", {
  corpus <- write_corpus()
  dir <- withr::local_tempdir()
  files <- member_files(dir, corpus)
  out <- file.path(dir, "a.zip")
  archive_write(out, files, names = names(corpus))
  lay <- zip_layout(read_bytes(out))
  expect_false(lay$zip64)
  for (e in lay$entries) {
    info <- e$name
    expect_identical(e$extra_len, 0, info = info)
    expect_identical(e$local_extra_len, 0, info = info)
    expect_identical(e$comment_len, 0, info = info)
    # Version made by 0: MS-DOS host, version 0 (APPNOTE.TXT 4.4.2), the
    # same whatever system wrote it; no file attributes.
    expect_identical(e$made_by, 0, info = info)
    expect_identical(e$external, 0, info = info)
    expect_identical(e$internal, 0, info = info)
    # Bit 11 (UTF-8 names) only: no data descriptor (bit 3), so the local
    # header carries the CRC-32 itself.
    expect_identical(e$flags, 2048, info = info)
    expect_identical(e$local_flags, 2048, info = info)
    expect_identical(e$local_crc, e$crc, info = info)
  }
  expect_identical(
    vapply(lay$entries, `[[`, 0, "crc"),
    vapply(unname(corpus), crc32_bytes, 0)
  )
})

test_that("mtime = \"fixed\" stores 1980-01-01 00:00:00, and archive_list() reads it back", {
  dir <- withr::local_tempdir()
  files <- member_files(dir, list(charToRaw("a"), charToRaw("b")))
  out <- file.path(dir, "a.zip")
  archive_write(out, files, names = c("a", "b"))
  lay <- zip_layout(read_bytes(out))
  # APPNOTE.TXT 4.4.6: date 0x0021 is 1980-01-01; time 0 is 00:00:00.
  for (e in lay$entries) {
    expect_identical(c(e$dos_date, e$dos_time, e$local_date, e$local_time), c(33, 0, 33, 0))
  }
  expect_identical(
    archive_list(archive_open(out))$mtime,
    rep(as.POSIXct("1980-01-01 00:00:00", tz = "UTC"), 2)
  )
})

test_that("given mtimes are stored as UTC MS-DOS fields, rounded down to an even second", {
  dir <- withr::local_tempdir()
  times <- as.POSIXct(
    c(
      "1980-01-01 00:00:00", "1980-01-01 00:00:01", "2026-12-02 12:34:56",
      "2026-12-02 12:34:57", "2038-01-19 03:14:08", "2107-12-31 23:59:58"
    ),
    tz = "UTC"
  )
  times[3] <- times[3] + 0.999
  files <- member_files(dir, rep(list(charToRaw("x")), length(times)))
  out <- file.path(dir, "t.zip")
  nm <- sprintf("m%d", seq_along(times))
  archive_write(out, files, names = nm, mtime = times)
  lay <- zip_layout(read_bytes(out))
  expected <- dos_fields(times)
  expect_identical(vapply(lay$entries, `[[`, 0, "dos_date"), expected$date)
  expect_identical(vapply(lay$entries, `[[`, 0, "dos_time"), expected$time)
  expect_identical(vapply(lay$entries, `[[`, 0, "local_date"), expected$date)
  even <- as.POSIXct(2 * (floor(as.numeric(times)) %/% 2), tz = "UTC")
  expect_identical(archive_list(archive_open(out))$mtime, even)

  # One time for every member, a POSIXlt, and a time in another zone: the
  # instant counts, not its zone.
  archive_write(out, files[1:2], names = nm[1:2], mtime = as.POSIXlt(times[[3]]))
  expect_identical(archive_list(archive_open(out))$mtime, rep(even[[3]], 2))
  tokyo <- as.POSIXct(format(times[[3]], tz = "Asia/Tokyo"), tz = "Asia/Tokyo")
  archive_write(out, files[1], names = nm[1], mtime = tokyo)
  expect_identical(archive_list(archive_open(out))$mtime, even[[3]])
})

test_that("two writes of the same inputs give the same bytes, which match the committed SHA-256", {
  dir <- withr::local_tempdir()
  members <- list(
    charToRaw("Hello, zuarchive.\n"),
    charToRaw(paste(sprintf("%d,%d\n", 1:200, (1:200)^2), collapse = "")),
    charToRaw("UTF-8 name\n")
  )
  files <- member_files(dir, members)
  nm <- c("hello.txt", "data/numbers.csv", "caf\u00e9/na\u00efve.txt")
  cases <- list(
    fixed = list(mtime = "fixed", compression = "deflate"),
    given = list(
      mtime = as.POSIXct("2026-12-02 12:34:56", tz = "UTC"),
      compression = "stored"
    )
  )
  # The committed sums: miniz's DEFLATE at level 6 from the libzukomp.a of
  # pedrobtz/zukomp#174 (f432dbf). A change here is a change in what every
  # user's archive holds, which design section 2 rules out without a
  # decision.
  golden <- c(
    fixed = "800029986b8b5f157f6e3c96a9cf1ceedb91199febeb7a61fe54e7eff110a413",
    given = "72530a32e94b14f58b8cb441b18211ee27df5593ae0b433f61a296b5d912e4a3"
  )
  for (case in names(cases)) {
    a <- file.path(dir, paste0(case, "-a.zip"))
    b <- file.path(dir, paste0(case, "-b.zip"))
    args <- cases[[case]]
    archive_write(a, files, names = nm, mtime = args$mtime, compression = args$compression)
    archive_write(b, files, names = nm, mtime = args$mtime, compression = args$compression)
    expect_identical(read_bytes(a), read_bytes(b), info = case)
    expect_identical(sha256_file(a), golden[[case]], info = case)
  }
})

test_that("the same bytes under LC_ALL=C, a hostile OutDec, scipen and digits, and any time zone", {
  dir <- withr::local_tempdir()
  files <- member_files(dir, list(charToRaw("one\n"), charToRaw("two\n")))
  nm <- c("caf\u00e9.txt", "\u65e5\u672c.txt")
  when <- as.POSIXct(c("2026-12-02 12:34:56", "1999-12-31 23:59:58"), tz = "UTC")
  ref <- file.path(dir, "ref.zip")
  archive_write(ref, files, names = nm, mtime = when)
  hostile <- file.path(dir, "hostile.zip")
  local({
    withr::local_locale(c(LC_CTYPE = "C", LC_COLLATE = "C", LC_TIME = "C"))
    withr::local_options(OutDec = ",", scipen = -5, digits = 3)
    withr::local_timezone("Pacific/Kiritimati")
    archive_write(hostile, files, names = nm, mtime = when)
  })
  expect_identical(read_bytes(hostile), read_bytes(ref))
  expect_identical(archive_list(archive_open(hostile))$name, nm)
  expect_identical(archive_list(archive_open(hostile))$mtime, when)
})

test_that("a name of 65535 bytes is written and read back; 65536 is refused", {
  dir <- withr::local_tempdir()
  file <- member_files(dir, list(charToRaw("long name\n")))
  big <- archive_limits(max_name = 70000)
  for (n in c(65534, 65535)) {
    name <- paste0(strrep("d/", (n - 1) %/% 2), if (n %% 2 == 0) "xx" else "x")
    expect_identical(nchar(name, "bytes"), as.integer(n))
    out <- file.path(dir, sprintf("%d.zip", n))
    archive_write(out, file, names = name)
    info <- sprintf("%d bytes", n)
    expect_identical(archive_list(archive_open(out, limits = big))$name, name, info = info)
    expect_identical(zip_layout(out)$entries[[1]]$name, name, info = info)
    # bsdtar reads the whole name; the zip package and Info-ZIP's unzip
    # stop at 511 and 4096 bytes, so they cannot be the oracle here.
    bsdtar <- system_tool("bsdtar")
    expect_identical(tool_lines(bsdtar, c("-tf", shQuote(out))), name, info = info)
  }
  name <- paste0(strrep("d/", 32767), "xx")
  expect_identical(nchar(name, "bytes"), 65536L)
  err <- expect_error(
    archive_write(file.path(dir, "65536.zip"), file, names = name),
    class = "zuarchive_error_path"
  )
  expect_identical(err$member, name)
  expect_false(file.exists(file.path(dir, "65536.zip")))
})

test_that("ZIP64 starts at 65535 members: 65534, 65535 and 65536 read back by zip::unzip()", {
  skip_if_not_installed("zip")
  skip_on_cran() # 65536 files extracted, three times
  dir <- withr::local_tempdir()
  empty <- member_files(dir, list(raw(0)))
  for (n in c(65534, 65535, 65536)) {
    out <- file.path(dir, sprintf("n%d.zip", n))
    nm <- sprintf("%05d", seq_len(n))
    archive_write(out, rep(empty, n), names = nm, compression = "stored")
    info <- sprintf("%d members", n)
    lay <- zip_layout(out, entries = FALSE)
    # APPNOTE.TXT 4.4.21-22: 0xFFFF in the end record means "see ZIP64".
    expect_identical(lay$zip64, n >= 65535, info = info)
    expect_identical(lay$count, n, info = info)
    listed <- zip::zip_list(out)
    expect_identical(listed$filename, nm, info = info)
    ex <- file.path(dir, sprintf("ex%d", n))
    zip::unzip(out, exdir = ex)
    expect_identical(sort(list.files(ex)), nm, info = info)
    expect_identical(nrow(archive_list(archive_open(out))), as.integer(n), info = info)
    unlink(c(out, ex), recursive = TRUE)
  }
})

test_that("ZIP64 starts at 4 GiB: members of 2^32 - 2, 2^32 - 1 and 2^32 bytes read back by zip::unzip()", {
  skip_if_not_installed("zip")
  skip_unless_big_tests()
  dir <- withr::local_tempdir()
  free <- free_bytes(dir)
  skip_if(!is.na(free) && free < 10 * 2^30, "less than 10 GiB free for the 4 GiB tests")
  src <- file.path(dir, "big.bin")
  limits <- archive_limits(max_member = 2^33, max_total = 2^33)
  for (size in 2^32 + c(-2, -1, 0)) {
    info <- sprintf("%.0f bytes", size)
    sparse_file(src, size)
    out <- file.path(dir, "big.zip")
    archive_write(out, c(src, src), names = c("big.bin", "after.bin"), compression = "stored")
    lay <- zip_layout(out)
    # The archive passes 4 GiB, so the end records are ZIP64's, and the
    # second member's header lies past 2^32: its offset is in the extra.
    expect_true(lay$zip64, info = info)
    expect_equal(lay$entries[[1]]$size, size, info = info)
    expect_equal(lay$entries[[1]]$compressed, size, info = info)
    expect_equal(lay$entries[[2]]$offset, 30 + 7 + size + if (size >= 2^32 - 1) 20 else 0, info = info)
    listed <- zip::zip_list(out)
    expect_equal(listed$uncompressed_size, c(size, size), info = info)
    expect_equal(archive_list(archive_open(out, limits = limits))$size, c(size, size), info = info)
    ex <- file.path(dir, "ex")
    # zip::unzip() checks each member's CRC-32 as it extracts.
    zip::unzip(out, files = "after.bin", exdir = ex)
    got <- file.path(ex, "after.bin")
    expect_equal(file.size(got), size, info = info)
    expect_identical(file_tail(got), charToRaw("ZUARCHIVE-TAIL!!"), info = info)
    unlink(c(out, ex, src), recursive = TRUE)
  }
})

test_that("archive_write() refuses its arguments with their classes", {
  dir <- withr::local_tempdir()
  file <- member_files(dir, list(charToRaw("x")))
  out <- file.path(dir, "o.zip")
  expect_path <- function(...) expect_error(archive_write(...), class = "zuarchive_error_path")
  expect_fmt <- function(...) expect_error(archive_write(...), class = "zuarchive_error_format")
  expect_nf <- function(...) expect_error(archive_write(...), class = "zuarchive_error_not_found")

  # path
  for (bad in list(NA_character_, "", c(out, out), 1, NULL, character(0))) {
    expect_path(bad, file)
  }
  expect_path(dir, file)
  expect_nf(file.path(dir, "no", "such", "o.zip"), file)

  # files
  for (bad in list(NA_character_, c(file, NA), "", 1, factor(file), list(file), TRUE)) {
    expect_path(out, bad, names = "a")
  }
  expect_path(out, dir, names = "a")
  err <- expect_nf(out, file.path(dir, "missing.txt"))
  expect_identical(err$path, file.path(dir, "missing.txt"))

  # format
  for (bad in list("TAR", "ZIP", "cfb", NA_character_, c("zip", "zip"), 1, NULL)) {
    expect_fmt(out, file, format = bad)
  }

  # names: type, length, NA, empty, repeated, unsafe, not plain
  expect_path(out, c(file, file), names = "a")
  expect_path(out, file, names = character(0))
  expect_path(out, file, names = NA_character_)
  expect_path(out, file, names = "")
  expect_path(out, file, names = factor("a"))
  expect_path(out, file, names = 1)
  err <- expect_path(out, c(file, file), names = c("a", "a"))
  expect_identical(err$member, "a")
  for (bad in c("../a", "/a", "a\\b", "C:a", "a/../b", "a/", "./a", "a//b", "a/.", ".")) {
    err <- expect_path(out, file, names = bad)
    expect_identical(err$member, bad, info = bad)
  }
  # Not refused: a Windows device name is a fine name elsewhere, and only
  # an extraction on Windows refuses it.
  archive_write(out, file, names = "aux.c")
  expect_identical(archive_list(archive_open(out))$name, "aux.c")
  bad <- "caf\xe9"
  Encoding(bad) <- "UTF-8"
  expect_path(out, file, names = bad)

  # mtime
  for (bad in list(
    "now", NA, 1700000000, Sys.Date(), as.POSIXct(NA),
    as.POSIXct(c("2000-01-01", "2001-01-01"), tz = "UTC"),
    as.POSIXct("1979-12-31 23:59:59", tz = "UTC"),
    as.POSIXct("2107-12-31 23:59:59", tz = "UTC"),
    as.POSIXct("2200-01-01", tz = "UTC"), c("fixed", "fixed"), NULL
  )) {
    expect_fmt(out, file, mtime = bad)
  }
  # The bounds themselves are accepted.
  for (ok in c("1980-01-01 00:00:00", "2107-12-31 23:59:58")) {
    archive_write(out, file, mtime = as.POSIXct(ok, tz = "UTC"))
    expect_identical(
      archive_list(archive_open(out))$mtime,
      as.POSIXct(ok, tz = "UTC")
    )
  }

  # compression
  for (bad in list("store", "zstd", "none", NA_character_, c("deflate", "stored"), 6, character(0))) {
    expect_fmt(out, file, compression = bad)
    expect_fmt(out, file, format = "tar", compression = bad)
  }
  # A value the format cannot use: tar does not compress members.
  expect_fmt(out, file, format = "tar", compression = "deflate")
})

test_that("a refusal leaves no archive and no temporary file, and an existing file untouched", {
  skip_on_os("windows")
  dir <- withr::local_tempdir()
  good <- member_files(dir, list(charToRaw("good")))
  locked <- file.path(dir, "locked.txt")
  writeBin(charToRaw("locked"), locked)
  Sys.chmod(locked, "000")
  withr::defer(Sys.chmod(locked, "644"))
  skip_if(file.access(locked, 4) == 0, "running as a user who reads any file")
  out <- file.path(dir, "out.zip")
  writeBin(charToRaw("before"), out)
  before <- tree(dir)
  err <- expect_error(
    archive_write(out, c(good, locked), names = c("good", "locked")),
    class = "zuarchive_error_not_found"
  )
  expect_identical(err$member, "locked")
  expect_identical(err$path, locked)
  expect_identical(read_bytes(out), charToRaw("before"))
  expect_identical(tree(dir), before)
})

test_that("an existing archive is replaced whole, and the path is returned invisibly", {
  dir <- withr::local_tempdir()
  file <- member_files(dir, list(charToRaw("new")))
  out <- file.path(dir, "o.zip")
  writeBin(as.raw(rep(0xff, 1e5)), out)
  expect_invisible(archive_write(out, file, names = "n"))
  expect_identical(archive_read(archive_open(out), "n"), charToRaw("new"))
  expect_identical(tree(dir), sort(c("o.zip", basename(file))))
})

test_that("the same file can be archived under several names, and names default to base names", {
  dir <- withr::local_tempdir()
  file <- member_files(dir, list(charToRaw("same")))
  out <- file.path(dir, "o.zip")
  archive_write(out, c(file, file), names = c("one", "two"))
  z <- archive_open(out)
  expect_identical(archive_list(z)$name, c("one", "two"))
  expect_identical(archive_read(z, "two"), charToRaw("same"))
  archive_write(out, file)
  expect_identical(archive_list(archive_open(out))$name, basename(file))
})

test_that("a name that is another name's directory is refused, as archive_extract() refuses it (#54)", {
  dir <- withr::local_tempdir()
  file <- member_files(dir, list(charToRaw("x")))
  out <- file.path(dir, "o.zip")
  for (format in c("zip", "tar")) {
    cases <- list(
      list(c("a", "a/b"), "a"),
      list(c("a/b", "a"), "a"),
      list(c("x", "a/b/c", "a/b"), "a/b")
    )
    for (case in cases) {
      names <- case[[1]]
      info <- paste(format, paste(names, collapse = " "))
      err <- expect_error(
        archive_write(out, rep(file, length(names)), format = format, names = names),
        class = "zuarchive_error_path",
        info = info
      )
      expect_identical(err$member, case[[2]], info = info)
      expect_match(conditionMessage(err), "directory", fixed = TRUE, info = info)
      expect_false(file.exists(out), info = info)
    }
    # A shared directory is no clash: "a/b" and "a/c" are written.
    archive_write(out, c(file, file), format = format, names = c("a/b", "a/c"))
    expect_identical(archive_list(archive_open(out))$name, c("a/b", "a/c"))
    unlink(out)
  }
})

test_that("a device, FIFO or socket in files is refused with _path before it is opened, in both formats (#50)", {
  skip_on_os("windows")
  dir <- withr::local_tempdir()
  good <- member_files(dir, list(charToRaw("good")))
  fifo <- file.path(dir, "fifo")
  made <- system2("mkfifo", shQuote(fifo), stdout = FALSE, stderr = FALSE)
  odd <- c("/dev/zero", "/dev/null", if (identical(made, 0L)) fifo)
  for (format in c("zip", "tar")) {
    for (f in odd) {
      out <- file.path(dir, paste0("o.", format))
      writeBin(charToRaw("before"), out)
      err <- expect_error(
        archive_write(out, c(good, f), format = format),
        class = "zuarchive_error_path",
        info = paste(format, f)
      )
      expect_identical(err$path, f, info = paste(format, f))
      expect_match(conditionMessage(err), "regular file", fixed = TRUE)
      # Nothing replaced.
      expect_identical(read_bytes(out), charToRaw("before"), info = paste(format, f))
    }
  }
  # A symbolic link to a regular file is that file.
  link <- file.path(dir, "link")
  file.symlink(good, link)
  out <- file.path(dir, "l.zip")
  archive_write(out, link)
  expect_identical(archive_read(archive_open(out), "link"), charToRaw("good"))
})

test_that("a file measured empty that holds bytes is ZUAR_E_READ in the ZIP writer, as in tar's (#50)", {
  # miniz never asks a member of size 0 for its bytes, so the writer's
  # probe for a file longer than measured never ran: the member was
  # written empty, with success. Driven at the .Call level, where the
  # size is the caller's, as it is when a file grows between file.size()
  # and the write.
  dir <- withr::local_tempdir()
  src <- file.path(dir, "six")
  writeBin(charToRaw("abcdef"), src)
  key <- list(charToRaw("six"))
  for (deflate in c(TRUE, FALSE)) {
    out <- file.path(dir, "o.zip")
    res <- .Call(zuarchive:::C_zuarchive_zip_write, out, key, src, 0, 315532800, deflate)
    expect_identical(res[[1L]], zuarchive_code("ZUAR_E_READ"), info = paste(deflate))
    expect_identical(res[[2L]], 1, info = paste(deflate))
  }
  out <- file.path(dir, "o.tar")
  res <- .Call(zuarchive:::C_zuarchive_tar_write, out, key, src, 0, 315532800)
  expect_identical(res[[1L]], zuarchive_code("ZUAR_E_READ"))
  # Measured right, both write it.
  res <- .Call(zuarchive:::C_zuarchive_zip_write, file.path(dir, "r.zip"), key, src, 6, 315532800, TRUE)
  expect_identical(res[[1L]], zuarchive_code("ZUAR_OK"))
  expect_identical(archive_read(archive_open(file.path(dir, "r.zip")), "six"), charToRaw("abcdef"))
})
