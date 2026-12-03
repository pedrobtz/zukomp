# tar read (roadmap Stage 5): Go's archive/tar testdata against the
# headers its reader_test.go expects; archives written by utils::tar(), GNU
# tar and bsdtar against utils::untar(); the truncation table of Go's
# TestReadTruncation; and what a reader hands over before a failure.

test_that("Go's archive/tar testdata lists and reads as Go's reader_test.go expects", {
  for (file in names(gotar_expected())) {
    want <- gotar_expected()[[file]]
    for (src in list(gotar_dir(file), read_bytes(gotar_dir(file)))) {
      z <- archive_open(src, format = "tar")
      if (is.character(want)) {
        expect_error(
          archive_list(z),
          class = paste0("zuarchive_error_", want),
          info = file
        )
        next
      }
      got <- archive_list(z)
      links <- tar_members(z)$link
      expect_identical(got$name, vapply(want, `[[`, "", "name"), info = file)
      expect_identical(got$type, vapply(want, `[[`, "", "type"), info = file)
      expect_identical(got$size, vapply(want, `[[`, 0, "size"), info = file)
      expect_identical(got$method, vapply(want, `[[`, "", "method"), info = file)
      # Within a microsecond: a double holds about 0.2 us at these times.
      expect_lt(max(abs(as.numeric(got$mtime) - vapply(want, `[[`, 0, "mtime"))), 1e-6)
      expect_identical(links, vapply(want, `[[`, "", "link"), info = file)
      expect_identical(attr(got$mtime, "tzone"), "UTC")
      for (i in seq_along(want)) {
        if (!is.null(want[[i]]$crc)) {
          bytes <- archive_read(z, want[[i]]$name)
          expect_length(bytes, want[[i]]$size)
          expect_identical(crc32_hex(bytes), want[[i]]$crc, info = paste(file, i))
        }
      }
    }
  }
})

test_that("every file of the Go tar corpus is read or refused with a class", {
  # The writer tests' files carry no reader expectations: each is listed or
  # refused, never anything else, and what lists reads whole and chunked
  # alike.
  for (file in list.files(gotar_dir(), pattern = "\\.tar$")) {
    z <- archive_open(gotar_dir(file), format = "tar")
    listed <- tryCatch(archive_list(z), zuarchive_error = function(e) e)
    if (inherits(listed, "zuarchive_error")) {
      expect_true(
        any(paste0("zuarchive_error_", c("malformed", "limit", "path")) %in% class(listed)),
        info = file
      )
      next
    }
    once <- !(listed$name %in% listed$name[duplicated(listed$name)])
    for (i in which(listed$type == "file" & listed$method == "stored" & once)) {
      whole <- archive_read(z, listed$name[[i]])
      expect_length(whole, listed$size[[i]])
      pieces <- list()
      archive_stream(z, listed$name[[i]], function(b) pieces[[length(pieces) + 1L]] <<- b, chunk_size = 7)
      expect_identical(do.call(c, c(list(raw(0)), pieces)), whole, info = file)
    }
  }
  # Two files whose data runs past their end: Go's writer tests read only
  # their headers (a 16 GiB member, written as a header alone).
  for (file in c("writer-big.tar", "writer-big-long.tar")) {
    expect_error(
      archive_list(archive_open(gotar_dir(file), format = "tar")),
      class = "zuarchive_error_malformed"
    )
  }
})

test_that("header-only types carry no data whatever their size field says (Go's TestReadHeaderOnly)", {
  z <- archive_open(gotar_dir("hdr-only.tar"))
  got <- archive_list(z)
  # 16 entries; the last 8 are the first 8 with the size field set.
  expect_identical(nrow(got), 16L)
  expect_identical(got$name[1:8], got$name[9:16])
  expect_identical(got$type[1:8], got$type[9:16])
  expect_identical(
    got$type[1:8],
    c("directory", "other", "file", "hardlink", "other", "other", "symlink", "symlink")
  )
  # The header-only entries list size 0 and read nothing; the FIFO and the
  # devices are "other", which is not read.
  links_dirs <- which(got$type %in% c("directory", "symlink", "hardlink"))
  expect_true(all(got$size[links_dirs] == 0))
  first <- !duplicated(got$name)
  for (i in which(first)) {
    if (got$type[[i]] == "other") {
      expect_error(archive_read(z, got$name[[i]]), class = "zuarchive_error_malformed")
    }
  }
  # Every name is there twice, so each read is refused as ambiguous; read
  # from the first half alone instead: eight headers and the one block of
  # "file"'s data, which ends cleanly at a block boundary.
  half <- archive_open(read_bytes(gotar_dir("hdr-only.tar"))[1:4608], format = "tar")
  h <- archive_list(half)
  expect_identical(h$name, got$name[1:8])
  for (i in seq_len(nrow(h))) {
    if (h$type[[i]] == "other") {
      expect_error(archive_read(half, h$name[[i]]), class = "zuarchive_error_format")
    } else if (h$type[[i]] == "file") {
      expect_length(archive_read(half, h$name[[i]]), h$size[[i]])
    } else {
      expect_identical(archive_read(half, h$name[[i]]), raw(0))
    }
  }
})

test_that("a member's first bytes are Go's (TestPartialRead)", {
  z <- archive_open(gotar_dir("gnu.tar"))
  expect_identical(rawToChar(archive_read(z, "small.txt")[1:4]), "Kilt")
  expect_identical(rawToChar(archive_read(z, "small2.txt")[1:6]), "Google")
  sparse <- archive_open(gotar_dir("sparse-formats.tar"))
  expect_identical(archive_read(sparse, "end", as = "text"), "end\n")
})

test_that("truncated archives end or fail as Go's TestReadTruncation says", {
  data1 <- read_bytes(gotar_dir("gnu.tar"))
  data2 <- c(read_bytes(gotar_dir("ustar-file-reg.tar")), raw(10 * 512))
  pax <- read_bytes(gotar_dir("pax-path-hdr.tar"))
  sparse <- read_bytes(gotar_dir("sparse-formats.tar"))
  trash <- rep(charToRaw("garbage "), 64)
  cut <- function(x, n) x[seq_len(n)]
  # input, the members Go reads, and whether Go ends cleanly (io.EOF) or
  # fails (io.ErrUnexpectedEOF, ErrHeader), which zuarchive refuses whole.
  cases <- list(
    list(raw(0), 0, TRUE),
    list(cut(data1, 511), 0, FALSE),
    list(cut(data1, 512), 1, FALSE),
    list(cut(data1, 1024), 1, TRUE),
    list(cut(data1, 1536), 2, FALSE),
    list(cut(data1, 2048), 2, TRUE),
    list(data1, 2, TRUE),
    list(c(cut(data1, 2048), cut(data2, 1536)), 3, TRUE),
    list(cut(data2, 511), 0, FALSE),
    list(cut(data2, 512), 1, FALSE),
    list(cut(data2, 1195), 1, FALSE),
    list(cut(data2, 1196), 1, TRUE),
    list(cut(data2, 1200), 1, TRUE),
    list(cut(data2, 1535), 1, TRUE),
    list(cut(data2, 1536), 1, TRUE),
    list(c(cut(data2, 1536), trash[1]), 1, FALSE),
    list(c(cut(data2, 1536), trash[1:511]), 1, FALSE),
    list(c(cut(data2, 1536), trash), 1, FALSE),
    list(cut(data2, 2048), 1, TRUE),
    list(c(cut(data2, 2048), trash[1]), 1, FALSE),
    list(c(cut(data2, 2048), trash[1:511]), 1, FALSE),
    list(c(cut(data2, 2048), trash), 1, FALSE),
    list(cut(data2, 2560), 1, TRUE),
    list(c(cut(data2, 2560), trash[1]), 1, TRUE),
    list(c(cut(data2, 2560), trash[1:511]), 1, TRUE),
    list(c(cut(data2, 2560), trash), 1, TRUE),
    list(cut(data2, 3072), 1, TRUE),
    list(c(pax, trash[1]), 0, FALSE),
    list(c(pax, trash[1:511]), 0, FALSE),
    list(cut(sparse, 511), 0, FALSE),
    list(cut(sparse, 512), 0, FALSE),
    list(cut(sparse, 3584), 1, TRUE),
    # Go ends cleanly here, inside or after the pax header of the second
    # member; zuarchive refuses a pax header with no member after it
    # (design section 7).
    list(cut(sparse, 9200), 1, FALSE),
    list(cut(sparse, 9216), 1, FALSE),
    list(cut(sparse, 9728), 2, FALSE),
    list(cut(sparse, 10240), 2, TRUE),
    list(cut(sparse, 11264), 2, FALSE),
    list(sparse, 5, TRUE),
    list(c(sparse, trash), 5, TRUE)
  )
  for (k in seq_along(cases)) {
    input <- cases[[k]][[1]]
    z <- archive_open(input, format = "tar")
    if (cases[[k]][[3]]) {
      expect_identical(nrow(archive_list(z)), as.integer(cases[[k]][[2]]), info = k)
    } else {
      expect_error(archive_list(z), class = "zuarchive_error_malformed", info = k)
    }
  }
  # Go's one clean end that zuarchive refuses (design section 7): a pax
  # header with no member after it.
  expect_error(
    archive_list(archive_open(pax, format = "tar")),
    class = "zuarchive_error_malformed"
  )
})

test_that("archives written by utils::tar(), GNU tar and bsdtar read as utils::untar() reads them", {
  for (file in c("utils.tar", "gnu.tar", "gnu-pax.tar", "bsdtar.tar")) {
    path <- fixture(file.path("tar", file))
    z <- archive_open(path)
    got <- archive_list(z)
    listed <- untar_internal(path, list = TRUE)
    expect_setequal(got$name, enc2utf8(listed))
    # The same bytes, member by member, as utils::untar() extracts them.
    ex <- withr::local_tempdir()
    untar_internal(path, exdir = ex)
    ref <- tree_files(ex)
    # utils::untar() copies a link on Windows; the link is checked below.
    ref$files[["tree/link"]] <- NULL
    files <- got$name[got$type == "file"]
    hard <- got$name[got$type == "hardlink"]
    expect_setequal(c(files, hard), names(ref$files))
    for (name in files) {
      expect_identical(archive_read(z, name), ref$files[[name]], info = paste(file, name))
    }
    # Links: the symbolic link's target, and the hard link to the file
    # GNU tar and bsdtar met first.
    members <- tar_members(z)
    expect_identical(members$link[members$name == "tree/link"], "hello.txt")
    if (.Platform$OS.type != "windows") {
      # utils::untar() on Windows copies a link, or skips it when its
      # target comes later in the archive: the oracle has no link to show.
      expect_symlink(file.path(ex, "tree/link"), "hello.txt")
    }
    if (file != "utils.tar") {
      expect_identical(got$type[got$name == "tree/hello.txt"], "hardlink")
      expect_identical(members$link[members$name == "tree/hello.txt"], "tree/hard.txt")
    }
  }
})

test_that("the reference writers' listings agree with GNU tar's and bsdtar's own", {
  for (tool in c("gnutar", "bsdtar")) {
    exe <- system_tool(tool)
    for (file in c("utils.tar", "gnu.tar", "gnu-pax.tar", "bsdtar.tar")) {
      path <- fixture(file.path("tar", file))
      listed <- tool_lines(exe, c("-tf", shQuote(path)), env = tool_env())
      Encoding(listed) <- "UTF-8"
      if (Sys.info()[["sysname"]] == "Darwin") {
        # macOS's libarchive prints pax (UTF-8) names decomposed (NFD).
        listed <- iconv(listed, "UTF-8-MAC", "UTF-8")
      }
      expect_setequal(archive_list(archive_open(path))$name, listed)
    }
  }
})

test_that("pax mtime records keep their fraction; ustar times are whole seconds", {
  at <- as.numeric(as.POSIXct("2026-12-02 00:00:00", tz = "UTC"))
  pax <- archive_list(archive_open(fixture("tar/gnu-pax.tar")))
  ustar <- archive_list(archive_open(fixture("tar/gnu.tar")))
  files <- pax$type == "file"
  expect_equal(as.numeric(pax$mtime[files]), rep(at + 0.5, sum(files)), tolerance = 0)
  expect_equal(as.numeric(ustar$mtime[ustar$type == "file"]), rep(at, sum(ustar$type == "file")), tolerance = 0)
  # A pax time before 1970, with a fraction, as Go's parsePAXTime reads it.
  b <- tar_build(tar_pax(list(mtime = "-1.25")), tar_entry("a", "x"))
  expect_identical(as.numeric(archive_list(archive_open(b, format = "tar"))$mtime), -1.25)
})

test_that("a name that is not UTF-8 is read as ISO 8859-1 and found by that name", {
  name <- as.raw(c(0x63, 0x61, 0x66, 0xe9)) # "caf\xe9"
  b <- tar_build(tar_entry(name, "latin\n"))
  z <- archive_open(b, format = "tar")
  expect_identical(archive_list(z)$name, "café")
  expect_identical(archive_read(z, "café", as = "text"), "latin\n")
  # Well-formed UTF-8 is kept as it is.
  u <- tar_build(tar_entry("café", "utf8\n"))
  expect_identical(archive_list(archive_open(u, format = "tar"))$name, "café")
})

test_that("a base-256 size is read; a negative one or one past 63 bits is malformed", {
  five <- as.raw(c(0x80, rep(0, 10), 5))
  b <- tar_build(tar_entry("a", "hello", size = five))
  expect_identical(archive_read(archive_open(b, format = "tar"), "a", as = "text"), "hello")
  for (bad in list(as.raw(rep(0xff, 12)), as.raw(c(0x80, rep(0xff, 11))), charToRaw("1234567x901"))) {
    expect_error(
      archive_list(archive_open(tar_build(tar_entry("a", "hello", size = bad)), format = "tar")),
      class = "zuarchive_error_malformed"
    )
  }
  # The largest base-256 size that fits in 63 bits is read as a size (and
  # refused only because the data is not there).
  big <- as.raw(c(0x80, 0, 0, 0, 0x7f, rep(0xff, 7)))
  expect_error(
    archive_list(archive_open(tar_build(tar_entry("a", size = big)), format = "tar")),
    class = "zuarchive_error_malformed"
  )
})

test_that("a pax or GNU record up to 1 MiB is read; one byte more is malformed", {
  for (n in c(2^20 - 1, 2^20, 2^20 + 1)) {
    b <- tar_build(pax_of_size(n), tar_entry("a", "x"))
    z <- archive_open(b, format = "tar")
    if (n <= 2^20) {
      expect_identical(archive_list(z)$name, "a", info = n)
    } else {
      expect_error(archive_list(z), class = "zuarchive_error_malformed", info = n)
    }
  }
  long <- function(n) {
    data <- c(rep(charToRaw("x"), n - 1), as.raw(0))
    c(tar_entry("././@LongLink", data, type = "L", format = "gnu"))
  }
  for (n in c(2^20 - 1, 2^20, 2^20 + 1)) {
    b <- tar_build(long(n), tar_entry("a", "x", format = "gnu"))
    z <- archive_open(b, format = "tar", limits = archive_limits(max_name = 2^21))
    if (n <= 2^20) {
      expect_identical(nchar(archive_list(z)$name), as.integer(n - 1), info = n)
    } else {
      expect_error(archive_list(z), class = "zuarchive_error_malformed", info = n)
    }
  }
})

test_that("pax and GNU records apply to the next member only, the last of each kind winning", {
  b <- tar_build(
    tar_pax(list(path = "first-pax")),
    tar_pax(list(path = "second-pax", mtime = "12.5")),
    tar_entry("ustar-name", "x"),
    tar_entry("plain", "y"),
    tar_gnu_long("first-long"),
    tar_gnu_long("second-long"),
    tar_entry("gnu-name", "z", format = "gnu"),
    tar_pax(list(path = "")),
    tar_entry("kept", "w"),
    tar_pax(list(path = "g-path"), type = "g"),
    tar_entry("after-global", "v")
  )
  got <- archive_list(archive_open(b, format = "tar"))
  expect_identical(got$name, c("second-pax", "plain", "second-long", "kept", "after-global"))
  expect_identical(as.numeric(got$mtime), c(12.5, 0, 0, 0, 0))
  # A record before a global header is one with no member after it.
  orphan <- tar_build(tar_pax(list(path = "lost")), tar_pax(list(path = "g"), type = "g"), tar_entry("a", "x"))
  expect_error(archive_list(archive_open(orphan, format = "tar")), class = "zuarchive_error_malformed")
})

test_that("an empty pax value keeps the header's own field, as Go's mergePAX does (#39)", {
  # Go keeps its records in a map, so a later record of a key replaces an
  # earlier one, and an empty value then leaves the ustar field in place.
  b <- tar_build(
    tar_pax(list(size = "3", size = "", mtime = "12", mtime = "")),
    tar_entry("a", "x", mtime = 7),
    tar_pax(list(size = "", mtime = "")),
    tar_entry("b", "yz", mtime = 9)
  )
  z <- archive_open(b, format = "tar")
  got <- archive_list(z)
  expect_identical(got$name, c("a", "b"))
  expect_identical(as.numeric(got$size), c(1, 2))
  expect_identical(as.numeric(got$mtime), c(7, 9))
  expect_identical(archive_read(z, "a"), charToRaw("x"))
  expect_identical(archive_read(z, "b"), charToRaw("yz"))
})

test_that("a pax uid or gid that is not a number, and a negative size, are malformed (#39)", {
  # Go: strconv.ParseInt on uid and gid, and handleRegularFile's nb < 0.
  ok <- tar_build(tar_pax(list(uid = "12", gid = "-3")), tar_entry("a", "x"))
  expect_identical(archive_list(archive_open(ok, format = "tar"))$name, "a")
  bad <- list(
    uid = tar_build(tar_pax(list(uid = "1x")), tar_entry("a", "x")),
    gid = tar_build(tar_pax(list(gid = " 2")), tar_entry("a", "x")),
    pax_size = tar_build(tar_pax(list(size = "-1")), tar_entry("a", "x")),
    # base-256 -1 in the ustar size field
    size = tar_build(tar_entry("a", "x", size = as.raw(rep(0xff, 12))))
  )
  for (case in names(bad)) {
    expect_error(
      archive_list(archive_open(bad[[case]], format = "tar")),
      class = "zuarchive_error_malformed",
      info = case
    )
  }
  # A directory's size is not read, negative or not (isHeaderOnlyType).
  dir <- tar_build(tar_entry("d/", type = "5", size = as.raw(rep(0xff, 12))))
  expect_identical(archive_list(archive_open(dir, format = "tar"))$type, "directory")
})

test_that("a duplicate name lists twice and reads as malformed", {
  z <- archive_open(fixture("hostile/tar-duplicate.tar"))
  expect_identical(archive_list(z)$name, c("good.txt", "a.txt", "a.txt"))
  err <- expect_error(archive_read(z, "a.txt"), class = "zuarchive_error_malformed")
  expect_identical(err$member, "a.txt")
})

test_that("directories and links read as raw(0); sparse files and other members are refused", {
  z <- archive_open(fixture("tar/gnu.tar"))
  expect_identical(archive_read(z, "tree/"), raw(0))
  expect_identical(archive_read(z, "tree/link"), raw(0))
  expect_identical(archive_read(z, "tree/hello.txt"), raw(0))
  n <- 0
  expect_identical(archive_stream(z, "tree/link", function(x) n <<- n + 1), 0)
  expect_identical(n, 0)
  sparse <- archive_open(gotar_dir("sparse-formats.tar"))
  err <- expect_error(archive_read(sparse, "sparse-gnu"), class = "zuarchive_error_format")
  expect_match(conditionMessage(err), "sparse")
  dev <- archive_open(read_bytes(gotar_dir("hdr-only.tar"))[1:5120], format = "tar")
  expect_error(archive_read(dev, "fifo"), class = "zuarchive_error_format")
})

test_that("a gzip tar is read as tar, and a header with ustar magic is tar whatever its first bytes", {
  # codecs/hello-gzfile.tar.gz, written by R's gzfile(), was refused
  # before Stage 6 (as hostile/tar-gzip.tar.gz); test-codecs.R holds the
  # codecs to the system tools.
  gz <- fixture("codecs/hello-gzfile.tar.gz")
  expect_identical(archive_format(gz), "tar")
  z <- archive_open(gz)
  expect_identical(archive_list(z)$name, "hello.txt")
  expect_identical(archive_read(z, "hello.txt", as = "text"), "zuarchive fixture\n")
  # A real tar whose first name starts with a compressor's magic is tar:
  # its checksum holds and it has ustar's magic at offset 257.
  # (Names that are not UTF-8 list as ISO 8859-1, so they are given as
  # raw bytes and the listing is read back by its own name.)
  starts <- list(charToRaw("BZh91AY"), as.raw(c(0x1f, 0x8b)), as.raw(c(0x28, 0xb5, 0x2f, 0xfd)))
  for (s in starts) {
    b <- tar_build(tar_entry(c(s, charToRaw(".txt")), "x"))
    z <- archive_open(b)
    l <- archive_list(z)
    expect_identical(nrow(l), 1L)
    expect_identical(archive_read(z, l$name), charToRaw("x"))
  }
})

test_that("a truncated member is malformed before anything is handed over", {
  for (src in list(fixture("hostile/tar-truncated.tar"), read_bytes(fixture("hostile/tar-truncated.tar")))) {
    z <- archive_open(src, format = "tar")
    expect_error(archive_list(z), class = "zuarchive_error_malformed")
    out <- "untouched"
    expect_error(out <- archive_read(z, "good.txt"), class = "zuarchive_error_malformed")
    expect_identical(out, "untouched")
    called <- 0
    err <- expect_error(
      archive_stream(z, "big.bin", function(x) called <<- called + 1, chunk_size = 100),
      class = "zuarchive_error_malformed"
    )
    expect_identical(err$delivered, 0)
    expect_identical(called, 0)
  }
})

test_that("a file cut short while it is read stops at the last whole chunk it had", {
  dir <- withr::local_tempdir()
  path <- file.path(dir, "a.tar")
  data <- as.raw(rep_len(0:255, 200000))
  writeBin(tar_build(tar_entry("big.bin", data)), path)
  z <- archive_open(path)
  got <- raw(0)
  cut_done <- FALSE
  err <- expect_error(
    archive_stream(z, "big.bin", function(chunk) {
      got <<- c(got, chunk)
      if (!cut_done) {
        # Keep the header and 70000 bytes of data.
        bytes <- read_bytes(path)
        writeBin(bytes[seq_len(512 + 70000)], path)
        cut_done <<- TRUE
      }
    }, chunk_size = 30000),
    class = "zuarchive_error_malformed"
  )
  expect_identical(err$delivered, 60000)
  expect_identical(got, data[1:60000])
})

test_that("tar reads the same from a path and from memory, whole and in every chunking", {
  for (file in c("tar/gnu.tar", "tar/bsdtar.tar", "tar/gnu-pax.tar")) {
    a <- archive_open(fixture(file))
    b <- archive_open(read_bytes(fixture(file)))
    expect_identical(archive_list(a), archive_list(b))
    for (name in archive_list(a)$name[archive_list(a)$type == "file"]) {
      whole <- archive_read(a, name)
      expect_identical(archive_read(b, name), whole)
      for (size in c(1, 7, 512, 513, 65536)) {
        pieces <- list()
        n <- archive_stream(b, name, function(x) pieces[[length(pieces) + 1L]] <<- x, chunk_size = size)
        expect_identical(n, as.numeric(length(whole)))
        expect_identical(do.call(c, c(list(raw(0)), pieces)), whole)
        lens <- lengths(pieces)
        if (length(lens) > 1L) expect_true(all(lens[-length(lens)] == size))
      }
    }
  }
})

test_that("a tar handle is checked like any other: released, changed, gone", {
  dir <- withr::local_tempdir()
  path <- file.path(dir, "a.tar")
  file.copy(fixture("tar/gnu.tar"), path)
  z <- archive_open(path)
  expect_identical(archive_format(z), "tar")
  writeBin(read_bytes(fixture("zip-one.zip")), path)
  expect_error(archive_list(z), class = "zuarchive_error_format")
  unlink(path)
  expect_error(archive_list(z), class = "zuarchive_error_not_found")
  r <- archive_open(read_bytes(fixture("tar/gnu.tar")))
  handle_release(r)
  expect_error(archive_list(r), class = "zuarchive_error")
})

test_that("a member with an empty name is listed, as Go lists it, and refused on extraction", {
  # Found by fuzz-tar: a header whose name field is all NULs.
  b <- tar_build(tar_entry("a.txt", "a"), tar_entry(raw(0), "x"))
  z <- archive_open(b, format = "tar")
  expect_identical(archive_list(z)$name, c("a.txt", ""))
  expect_error(archive_read(z, ""), class = "zuarchive_error_path")
  parent <- withr::local_tempdir()
  expect_error(archive_extract(z, file.path(parent, "out")), class = "zuarchive_error_path")
  expect_identical(list.files(parent, all.files = TRUE, recursive = TRUE), character(0))
})

test_that("a NUL in a pax GNU.sparse.name is _path, as one in a pax path is", {
  # Found by fuzz-tar: the sparse name replaced the member's name with
  # its NUL inside.
  nul <- as.raw(c(0x61, 0x00, 0x62))
  for (records in list(
    list(path = nul),
    list(GNU.sparse.name = nul),
    list(GNU.sparse.major = "0", GNU.sparse.minor = "1", GNU.sparse.name = nul, GNU.sparse.size = "1")
  )) {
    b <- tar_build(tar_pax(records), tar_entry("a.txt", "x"))
    expect_error(
      archive_list(archive_open(b, format = "tar")),
      class = "zuarchive_error_path",
      info = names(records)
    )
  }
})
