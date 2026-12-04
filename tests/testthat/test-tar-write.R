# archive_write(format = "tar") (roadmap Stage 5; design sections 2 and 5).
# The oracle is what other readers make of the bytes: utils::untar()'s own
# reader, and GNU tar and bsdtar where they are installed (the coverage job
# requires them); the fields POSIX.1-2017's ustar and pax layouts say the
# bytes hold (tar_layout(), written from the standard, not from
# zuarchive's reader); and committed SHA-256 sums of archives that must
# never change.

test_that("every member is read back by utils::untar(), bytes compared", {
  corpus <- write_corpus()
  corpus[[name_of(100)]] <- charToRaw("100\n")
  corpus[[name_of(101)]] <- charToRaw("101\n")
  corpus[[name_of(255)]] <- charToRaw("255\n")
  corpus[["block.bin"]] <- as.raw(rep_len(1:255, 512))
  corpus[["block-and-one.bin"]] <- as.raw(rep_len(1:255, 513))
  dir <- withr::local_tempdir()
  files <- member_files(dir, corpus)
  out <- file.path(dir, "out.tar")
  expect_identical(archive_write(out, files, names = names(corpus), format = "tar"), out)
  expect_identical(enc2utf8(untar_internal(out, list = TRUE)), names(corpus))
  ex <- file.path(dir, "untar")
  untar_internal(out, exdir = ex)
  for (i in seq_along(corpus)) {
    expect_identical(read_bytes(file.path(ex, names(corpus)[[i]])), corpus[[i]], info = names(corpus)[[i]])
  }
  # zuarchive's own reader, the round trip.
  z <- archive_open(out)
  expect_identical(archive_format(out), "tar")
  expect_identical(archive_list(z)$name, names(corpus))
  expect_identical(archive_list(z)$method, rep("stored", length(corpus)))
  expect_identical(unname(read_all(z)), unname(corpus))
})

test_that("GNU tar and bsdtar list and extract every member as written", {
  corpus <- write_corpus()
  corpus[[name_of(100)]] <- charToRaw("100\n")
  corpus[[name_of(101)]] <- charToRaw("101\n")
  corpus[[name_of(255)]] <- charToRaw("255\n")
  dir <- withr::local_tempdir()
  files <- member_files(dir, corpus)
  out <- file.path(dir, "out.tar")
  archive_write(out, files, names = names(corpus), format = "tar")
  for (tool in c("gnutar", "bsdtar")) {
    exe <- system_tool(tool)
    listed <- tool_lines(exe, c("-tf", shQuote(out)), env = tool_env())
    Encoding(listed) <- "UTF-8"
    if (tool == "bsdtar" && identical(Sys.info()[["sysname"]], "Darwin")) {
      # macOS's libarchive prints pax (UTF-8) names decomposed (NFD).
      listed <- iconv(listed, "UTF-8-MAC", "UTF-8")
    }
    expect_identical(listed, names(corpus), info = tool)
    ex <- file.path(dir, tool)
    dir.create(ex)
    status <- system2(exe, c("-xf", shQuote(out), "-C", shQuote(ex)), env = tool_env())
    expect_identical(status, 0L, info = tool)
    for (i in seq_along(corpus)) {
      expect_identical(
        read_bytes(file.path(ex, names(corpus)[[i]])),
        corpus[[i]],
        info = paste(tool, names(corpus)[[i]])
      )
    }
  }
})

test_that("each header is plain ustar, with a pax header only for a name past 100 bytes or not ASCII", {
  dir <- withr::local_tempdir()
  nm <- c(name_of(99), name_of(100), name_of(101), name_of(255), "café.txt", "a.txt")
  data <- list(raw(0), as.raw(1), as.raw(rep(2, 511)), as.raw(rep(3, 512)), as.raw(rep(4, 513)), charToRaw("x"))
  files <- member_files(dir, data)
  out <- file.path(dir, "out.tar")
  at <- as.POSIXct("2026-12-02 12:34:56", tz = "UTC")
  archive_write(out, files, names = nm, mtime = at, format = "tar")
  bytes <- read_bytes(out)
  lay <- tar_layout(bytes)
  # The end: two zero blocks, nothing after them (no record padding).
  expect_identical(lay$zeros, 2)
  expect_identical(lay$tail, 0)
  expect_identical(length(bytes) %% 512L, 0L)
  needs_pax <- nchar(nm, "bytes") > 100 | grepl("[^ -~]", nm)
  expect_identical(needs_pax, c(FALSE, FALSE, TRUE, TRUE, TRUE, FALSE))
  h <- lay$headers
  expect_length(h, length(nm) + sum(needs_pax))
  k <- 1
  for (i in seq_along(nm)) {
    if (needs_pax[[i]]) {
      expect_identical(h[[k]]$type, "x", info = nm[[i]])
      rec <- pax_records(h[[k]]$data)
      expect_identical(names(rec), "path", info = nm[[i]])
      expect_identical(rec$path, charToRaw(enc2utf8(nm[[i]])), info = nm[[i]])
      k <- k + 1
    }
    e <- h[[k]]
    k <- k + 1
    info <- nm[[i]]
    expect_identical(e$type, "0", info = info)
    expect_true(e$checksum_ok, info = info)
    expect_identical(e$magic, c(charToRaw("ustar"), as.raw(0)), info = info)
    expect_identical(e$version, charToRaw("00"), info = info)
    expect_identical(e$mode, "0000644", info = info)
    expect_identical(c(e$uid, e$gid), c("0000000", "0000000"), info = info)
    expect_identical(c(e$uname, e$gname, e$prefix, e$link), rep("", 4), info = info)
    expect_identical(e$size, as.numeric(length(data[[i]])), info = info)
    expect_identical(e$data, data[[i]], info = info)
    expect_identical(e$mtime, as.numeric(at), info = info)
    # The name field: the whole name when it fits, else its first 100
    # bytes cut at a character's boundary.
    name <- charToRaw(enc2utf8(nm[[i]]))
    if (length(name) <= 100) {
      expect_identical(e$name_raw[seq_along(name)], name, info = info)
    } else {
      expect_identical(e$name_raw, name[1:100], info = info)
    }
  }
})

test_that("a name cut to 100 bytes for its ustar field is cut between characters", {
  dir <- withr::local_tempdir()
  # 99 ASCII bytes, then a two-byte character straddling byte 100.
  name <- paste0(strrep("a", 99), "é", "z")
  file <- member_files(dir, list(charToRaw("x")))
  out <- file.path(dir, "o.tar")
  archive_write(out, file, names = name, format = "tar")
  h <- tar_layout(read_bytes(out))$headers
  expect_identical(h[[2]]$name_raw, c(charToRaw(strrep("a", 99)), as.raw(0)))
  expect_identical(archive_list(archive_open(out))$name, name)
})

test_that("an archive with no members is two zero blocks, and reads as empty", {
  dir <- withr::local_tempdir()
  out <- file.path(dir, "empty.tar")
  archive_write(out, character(0), format = "tar")
  expect_identical(read_bytes(out), raw(1024))
  expect_identical(nrow(archive_list(archive_open(out, format = "tar"))), 0L)
  expect_identical(untar_internal(out, list = TRUE), character(0))
})

test_that("mtime = \"fixed\" is 1980-01-01; given times are whole seconds from 1970 to 2242", {
  dir <- withr::local_tempdir()
  file <- member_files(dir, list(charToRaw("t")))
  out <- file.path(dir, "o.tar")
  fixed <- as.POSIXct("1980-01-01", tz = "UTC")
  archive_write(out, file, format = "tar")
  expect_identical(tar_layout(read_bytes(out))$headers[[1]]$mtime, as.numeric(fixed))
  expect_identical(archive_list(archive_open(out))$mtime, fixed)
  first <- as.POSIXct(0, tz = "UTC")
  last <- as.POSIXct(8589934591, tz = "UTC")
  expect_identical(format(last, "%Y-%m-%d %H:%M:%S"), "2242-03-16 12:56:31")
  for (ok in list(first, last, as.POSIXct(1234567890.75, tz = "UTC"))) {
    archive_write(out, file, mtime = ok, format = "tar")
    want <- floor(as.numeric(ok))
    expect_identical(tar_layout(read_bytes(out))$headers[[1]]$mtime, want)
    expect_identical(as.numeric(archive_list(archive_open(out))$mtime), want)
  }
  for (bad in list(first - 1, last + 1, as.POSIXct(-0.5, tz = "UTC"))) {
    expect_error(
      archive_write(out, file, mtime = bad, format = "tar"),
      class = "zuarchive_error_format"
    )
  }
})

test_that("two writes of the same inputs give the same bytes, which match the committed SHA-256", {
  dir <- withr::local_tempdir()
  members <- list(
    charToRaw("Hello, zuarchive.\n"),
    charToRaw(paste(sprintf("%d,%d\n", 1:200, (1:200)^2), collapse = "")),
    charToRaw("UTF-8 name\n"),
    charToRaw("long name\n")
  )
  files <- member_files(dir, members)
  nm <- c("hello.txt", "data/numbers.csv", "café/naïve.txt", name_of(150))
  cases <- list(
    fixed = "fixed",
    given = as.POSIXct("2026-12-02 12:34:56", tz = "UTC")
  )
  # A change here is a change in what every user's archive holds, which
  # design section 2 rules out without a decision.
  golden <- c(
    fixed = "7bf25037b4a768d9db7adad09d580436ae7374aceaf32ace0475838801af78d7",
    given = "758663851db2929af3da7eb7fd3cc6629feb12e35a7b79951d2b9ab4d44c7992"
  )
  for (case in names(cases)) {
    a <- file.path(dir, paste0(case, "-a.tar"))
    b <- file.path(dir, paste0(case, "-b.tar"))
    archive_write(a, files, names = nm, mtime = cases[[case]], format = "tar")
    archive_write(b, files, names = nm, mtime = cases[[case]], format = "tar")
    expect_identical(read_bytes(a), read_bytes(b), info = case)
    expect_identical(sha256_file(a), golden[[case]], info = case)
  }
})

test_that("the same tar bytes under LC_ALL=C, a hostile OutDec, scipen and digits, and any time zone", {
  dir <- withr::local_tempdir()
  files <- member_files(dir, list(charToRaw("one\n"), charToRaw("two\n")))
  nm <- c("café.txt", "日本.txt")
  when <- as.POSIXct(c("2026-12-02 12:34:56", "1975-12-31 23:59:59"), tz = "UTC")
  ref <- file.path(dir, "ref.tar")
  archive_write(ref, files, names = nm, mtime = when, format = "tar")
  hostile <- file.path(dir, "hostile.tar")
  local({
    withr::local_locale(c(LC_CTYPE = "C", LC_COLLATE = "C", LC_TIME = "C"))
    withr::local_options(OutDec = ",", scipen = -5, digits = 3)
    withr::local_timezone("Pacific/Kiritimati")
    archive_write(hostile, files, names = nm, mtime = when, format = "tar")
  })
  expect_identical(read_bytes(hostile), read_bytes(ref))
  expect_identical(archive_list(archive_open(hostile))$name, nm)
  expect_identical(archive_list(archive_open(hostile))$mtime, when)
})

test_that("a tar name of 65535 bytes is written and read back; 65536 is refused", {
  dir <- withr::local_tempdir()
  file <- member_files(dir, list(charToRaw("long name\n")))
  big <- archive_limits(max_name = 70000)
  for (n in c(65534, 65535)) {
    name <- paste0(strrep("d/", (n - 1) %/% 2), if (n %% 2 == 0) "xx" else "x")
    expect_identical(nchar(name, "bytes"), as.integer(n))
    out <- file.path(dir, sprintf("%d.tar", n))
    archive_write(out, file, names = name, format = "tar")
    info <- sprintf("%d bytes", n)
    expect_identical(archive_list(archive_open(out, limits = big))$name, name, info = info)
    expect_identical(
      rawToChar(pax_records(tar_layout(read_bytes(out))$headers[[1]]$data)$path),
      name,
      info = info
    )
    bsdtar <- system_tool("bsdtar")
    expect_identical(tool_lines(bsdtar, c("-tf", shQuote(out))), name, info = info)
  }
  name <- paste0(strrep("d/", 32767), "xx")
  err <- expect_error(
    archive_write(file.path(dir, "65536.tar"), file, names = name, format = "tar"),
    class = "zuarchive_error_path"
  )
  expect_identical(err$member, name)
  expect_false(file.exists(file.path(dir, "65536.tar")))
})

test_that("compression = NULL is each format's default; stored is tar's only one", {
  dir <- withr::local_tempdir()
  file <- member_files(dir, list(charToRaw(strrep("compressible ", 100))))
  zip <- file.path(dir, "o.zip")
  archive_write(zip, file, names = "a")
  expect_identical(archive_list(archive_open(zip))$method, "deflate")
  tar <- file.path(dir, "o.tar")
  archive_write(tar, file, names = "a", format = "tar")
  default <- read_bytes(tar)
  archive_write(tar, file, names = "a", format = "tar", compression = "stored")
  expect_identical(read_bytes(tar), default)
  expect_identical(archive_list(archive_open(tar))$method, "stored")
  err <- expect_error(
    archive_write(tar, file, names = "a", format = "tar", compression = "deflate"),
    class = "zuarchive_error_format"
  )
  expect_identical(read_bytes(tar), default)
})

test_that("a refused tar write leaves no archive and no temporary file, and an existing file untouched", {
  skip_on_os("windows")
  dir <- withr::local_tempdir()
  good <- member_files(dir, list(charToRaw("good")))
  locked <- file.path(dir, "locked.txt")
  writeBin(charToRaw("locked"), locked)
  Sys.chmod(locked, "000")
  withr::defer(Sys.chmod(locked, "644"))
  skip_if(file.access(locked, 4) == 0, "running as a user who reads any file")
  out <- file.path(dir, "out.tar")
  writeBin(charToRaw("before"), out)
  before <- tree(dir)
  err <- expect_error(
    archive_write(out, c(good, locked), names = c("good", "locked"), format = "tar"),
    class = "zuarchive_error_not_found"
  )
  expect_identical(err$member, "locked")
  expect_identical(read_bytes(out), charToRaw("before"))
  expect_identical(tree(dir), before)
})

test_that("a written tar extracts back to the files it was written from", {
  corpus <- write_corpus()
  dir <- withr::local_tempdir()
  files <- member_files(dir, corpus)
  out <- file.path(dir, "out.tar")
  archive_write(out, files, names = names(corpus), format = "tar")
  ex <- file.path(dir, "ex")
  archive_extract(archive_open(out), ex)
  got <- tree_files(ex)$files
  expect_setequal(names(got), names(corpus))
  for (name in names(corpus)) {
    expect_identical(got[[name]], corpus[[name]], info = name)
  }
})

test_that("mtime = \"file\" dates each member as its file is, in both formats (#55)", {
  dir <- withr::local_tempdir()
  files <- member_files(dir, list(charToRaw("a"), charToRaw("b"), charToRaw("c")))
  when <- as.POSIXct(
    c("2001-02-03 04:05:06", "2020-02-29 23:59:59", "1999-12-31 00:00:01"),
    tz = "UTC"
  ) + c(0.75, 0, 0.5)
  Sys.setFileTime(files, when)
  # The file system's own times, read back as R reads them: the oracle.
  on_disk <- floor(as.numeric(file.mtime(files)))
  out <- file.path(dir, "o")
  archive_write(out, files, names = c("a", "b", "c"), mtime = "file")
  expect_identical(as.numeric(archive_list(archive_open(out))$mtime), 2 * (on_disk %/% 2))
  archive_write(out, files, names = c("a", "b", "c"), mtime = "file", format = "tar")
  expect_identical(as.numeric(archive_list(archive_open(out))$mtime), on_disk)
  # A file dated before what the format holds is refused with _format,
  # naming the file.
  Sys.setFileTime(files[[2]], as.POSIXct("1975-06-01", tz = "UTC"))
  unlink(out)
  err <- expect_error(
    archive_write(out, files, names = c("a", "b", "c"), mtime = "file"),
    class = "zuarchive_error_format"
  )
  expect_identical(err$path, files[[2]])
  expect_identical(err$member, "b")
  expect_false(file.exists(out))
  # tar starts in 1970, so the same file is written there.
  archive_write(out, files, names = c("a", "b", "c"), mtime = "file", format = "tar")
  expect_identical(
    as.numeric(archive_list(archive_open(out))$mtime)[[2]],
    as.numeric(as.POSIXct("1975-06-01", tz = "UTC"))
  )
})
