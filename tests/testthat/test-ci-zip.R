# The archive layer's tests whose oracle is the zip package (zip::zip(),
# zip::zip_list(), zip::unzip()), moved here from the files named below
# (#208). zip is no dependency of zukomp, the family's rule, so this file
# is .Rbuildignore'd and never in the built package; native-checks.yaml's
# oracles job installs zip and runs it, as devtools::test() does wherever
# zip is installed. Each test still skips without it.

# ---- From test-extract.R ----------------------------------------------

test_that("an archive from the zip package extracts to the bytes it was made from", {
  skip_if_not_installed("zip")
  src <- withr::local_tempdir()
  dir.create(file.path(src, "d", "e"), recursive = TRUE)
  files <- list(
    "top.txt" = charToRaw("top\n"),
    "d/mid.bin" = as.raw(0:255),
    "d/e/deep.txt" = charToRaw(strrep("deep ", 1000)),
    "d/e/empty" = raw(0)
  )
  for (n in names(files)) {
    writeBin(files[[n]], file.path(src, n))
  }
  zipfile <- file.path(withr::local_tempdir(), "ref.zip")
  withr::with_dir(src, zip::zip(zipfile, names(files), mode = "mirror"))
  exdir <- withr::local_tempdir()
  written <- archive_extract(zipfile, exdir)
  listed <- archive_list(archive_open(zipfile))$name
  expect_identical(written, file.path(exdir, sub("/$", "", listed)))
  for (n in names(files)) {
    expect_identical(read_bytes(file.path(exdir, n)), files[[n]], info = n)
  }
})

# ---- From test-format.R -----------------------------------------------

test_that("archives written now by zip::zip() and utils::tar() are detected", {
  skip_if_not_installed("zip")
  dir <- withr::local_tempdir()
  writeLines("member", file.path(dir, "m.txt"))
  withr::with_dir(dir, {
    zip::zip("a.zip", "m.txt")
    utils::tar("a.tar", "m.txt", tar = "internal", compression = "none")
  })
  expect_identical(archive_format(file.path(dir, "a.zip")), "zip")
  expect_identical(archive_format(file.path(dir, "a.tar")), "tar")
})

# ---- From test-zip-read.R ---------------------------------------------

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

# ---- From test-zip-write.R --------------------------------------------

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

# ---- From test-zipbuild.R ---------------------------------------------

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
