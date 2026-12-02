# archive_format() against the magic numbers the specifications define
# (helper-zuarchive.R's `magic`, cited there), and against archives written
# by reference writers: zip::zip(), utils::tar() and the system tar.

test_that("a ZIP local file header at offset 0 is zip (APPNOTE 4.3.7)", {
  expect_identical(archive_format(magic$zip_local), "zip")
  expect_identical(archive_format(with_magic(magic$zip_local, 0, 1000)), "zip")
})

test_that("an end of central directory record at offset 0 is zip (APPNOTE 4.3.16)", {
  # An archive with no members is that record alone.
  expect_identical(archive_format(magic$zip_eocd), "zip")
  expect_identical(archive_format(c(magic$zip_eocd, raw(18))), "zip")
})

test_that("the CFB header signature at offset 0 is cfb ([MS-CFB] 2.2)", {
  expect_identical(archive_format(magic$cfb), "cfb")
  expect_identical(archive_format(with_magic(magic$cfb, 0, 512)), "cfb")
})

test_that("ustar magic at offset 257 is tar (POSIX ustar)", {
  expect_identical(archive_format(with_magic(magic$tar_posix, 257, 512)), "tar")
})

test_that("GNU magic at offset 257 is tar (GNU tar OLDGNU_MAGIC)", {
  expect_identical(archive_format(with_magic(magic$tar_gnu, 257, 512)), "tar")
})

test_that("each magic number is detected at its offset and at no other", {
  for (m in c("zip_local", "zip_eocd", "cfb")) {
    expect_identical(archive_format(with_magic(magic[[m]], 1, 600)), NA_character_)
  }
  for (m in c("tar_posix", "tar_gnu")) {
    expect_identical(archive_format(with_magic(magic[[m]], 256, 600)), NA_character_)
    expect_identical(archive_format(with_magic(magic[[m]], 258, 600)), NA_character_)
  }
})

test_that("empty, short and random bytes are NA", {
  expect_identical(archive_format(raw()), NA_character_)
  expect_identical(archive_format(as.raw(0x50)), NA_character_)
  expect_identical(archive_format(magic$zip_local[1:3]), NA_character_)
  expect_identical(archive_format(magic$cfb[1:7]), NA_character_)
  expect_identical(archive_format(charToRaw("plain text, not an archive")), NA_character_)
  expect_identical(archive_format(read_bytes(fixture("random.bin"))), NA_character_)
  withr::local_seed(42)
  for (i in 1:50) {
    bytes <- as.raw(sample.int(256, sample.int(2048, 1), replace = TRUE) - 1L)
    # Random bytes can carry a magic number only by chance; the expectation
    # is computed from the specifications' bytes, not assumed.
    expected <- if (length(bytes) >= 4 &&
      (identical(bytes[1:4], magic$zip_local) ||
        identical(bytes[1:4], magic$zip_eocd))) {
      "zip"
    } else {
      NA_character_
    }
    expect_identical(archive_format(bytes), expected)
  }
})

test_that("a tar magic number cut short is NA, at limit - 1, limit and limit + 1", {
  # POSIX: "ustar\0" ends at offset 263, so 263 bytes are the least that hold it.
  posix <- with_magic(magic$tar_posix, 257, 264)
  expect_identical(archive_format(posix[1:262]), NA_character_)
  expect_identical(archive_format(posix[1:263]), "tar")
  expect_identical(archive_format(posix[1:264]), "tar")
  # GNU: "ustar  \0" ends at offset 265; its first six bytes, "ustar ", are
  # not the POSIX magic, so 264 bytes are not yet tar.
  gnu <- with_magic(magic$tar_gnu, 257, 266)
  expect_identical(archive_format(gnu[1:264]), NA_character_)
  expect_identical(archive_format(gnu[1:265]), "tar")
  expect_identical(archive_format(gnu[1:266]), "tar")
})

test_that("ZIP magic wins over tar magic in the same bytes", {
  # A tar header starts with a member name, which may be any bytes; a ZIP's
  # magic is fixed at offset 0. design section 5 records the order.
  bytes <- with_magic(magic$tar_posix, 257, 512)
  bytes[1:4] <- magic$zip_local
  expect_identical(archive_format(bytes), "zip")
  bytes[1:8] <- magic$cfb
  expect_identical(archive_format(bytes), "cfb")
})

test_that("archives from reference writers are detected", {
  expect_identical(archive_format(fixture("zip-one.zip")), "zip")
  expect_identical(archive_format(fixture("zip-empty.zip")), "zip")
  expect_identical(archive_format(fixture("tar-ustar.tar")), "tar")
  expect_identical(archive_format(fixture("tar-gnu.tar")), "tar")
  expect_identical(archive_format(fixture("cfb-header.cfb")), "cfb")
  expect_identical(archive_format(fixture("random.bin")), NA_character_)
})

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

test_that("a GNU-format tar from the system tar is detected", {
  # GNU tar (Linux legs) and bsdtar (macOS) both write GNU's old format on
  # request; it is the second tar magic, written by a reference tool.
  tar <- Sys.which("tar")
  skip_if(!nzchar(tar), "no system tar")
  version <- suppressWarnings(system2(tar, "--version", stdout = TRUE, stderr = TRUE))
  fmt <- if (any(grepl("GNU tar", version))) {
    "--format=gnu"
  } else if (any(grepl("bsdtar", version))) {
    "--format=gnutar"
  } else {
    skip("system tar is neither GNU tar nor bsdtar")
  }
  dir <- withr::local_tempdir()
  writeLines("member", file.path(dir, "m.txt"))
  status <- withr::with_dir(dir, system2(tar, c(fmt, "-cf", "a.tar", "m.txt")))
  expect_identical(status, 0L)
  bytes <- read_bytes(file.path(dir, "a.tar"))
  expect_identical(bytes[258:265], magic$tar_gnu)
  expect_identical(archive_format(bytes), "tar")
})

test_that("a path and its bytes give the same answer", {
  # Differential: the file is read by C's stdio, the raw vector by
  # reference; the two routes must agree on every fixture.
  for (name in c(
    "zip-one.zip", "zip-empty.zip", "tar-ustar.tar", "tar-gnu.tar",
    "cfb-header.cfb", "random.bin"
  )) {
    path <- fixture(name)
    expect_identical(archive_format(path), archive_format(read_bytes(path)), info = name)
  }
  # And at sizes either side of the 512 bytes a path read takes.
  dir <- withr::local_tempdir()
  for (n in c(0, 1, 263, 511, 512, 513, 4096)) {
    bytes <- with_magic(magic$tar_posix, 257, n)
    path <- file.path(dir, sprintf("t%d", n))
    writeBin(bytes, path)
    expect_identical(archive_format(path), archive_format(bytes), info = n)
  }
})

test_that("a non-ASCII path is read like any other", {
  skip_if_not(l10n_info()[["UTF-8"]], "not a UTF-8 locale")
  dir <- withr::local_tempdir()
  path <- file.path(dir, "été-文件.zip")
  file.copy(fixture("zip-one.zip"), path)
  expect_identical(archive_format(path), "zip")
  expect_identical(archive_format(archive_open(path)), "zip")
  # Refused, the condition carries the name as given.
  missing <- file.path(dir, "manquant-文件.zip")
  err <- expect_error(archive_open(missing), class = "zuarchive_error_not_found")
  expect_identical(basename(enc2utf8(err$path)), "manquant-文件.zip")
  expect_match(conditionMessage(err), "manquant-文件.zip", fixed = TRUE)
})

test_that("archive_format() refuses what is not a path, raw vector or handle", {
  for (x in list(1, 1L, TRUE, NULL, list(), NA, NA_character_, "", c("a", "b"), character())) {
    expect_error(archive_format(x), class = "zuarchive_error_path")
  }
  expect_error(archive_format(withr::local_tempdir()), class = "zuarchive_error_path")
})

test_that("archive_format() on a missing file is zuarchive_error_not_found", {
  missing <- file.path(withr::local_tempdir(), "no-such.zip")
  err <- expect_error(archive_format(missing), class = "zuarchive_error_not_found")
  expect_s3_class(err, "zuarchive_error")
  expect_identical(basename(err$path), "no-such.zip")
})

test_that("an unreadable file is zuarchive_error_not_found", {
  skip_on_os("windows")
  # root reads anything, so the permission cannot bite in a root container.
  skip_if(identical(unname(Sys.info()[["effective_user"]]), "root"), "running as root")
  path <- file.path(withr::local_tempdir(), "locked.zip")
  file.copy(fixture("zip-one.zip"), path)
  Sys.chmod(path, "000")
  withr::defer(Sys.chmod(path, "644"))
  expect_error(archive_format(path), class = "zuarchive_error_not_found")
})
