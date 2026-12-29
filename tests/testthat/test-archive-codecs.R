# The codecs from zukomp (roadmap Stage 6): tar inside gzip, zstd or lz4,
# detected from the bytes, and ZIP members with method 93 (Zstandard).
# The oracle for outer compression is the system tools: each fixture under
# fixtures/codecs/ is a Stage 5 reference tar compressed by gzip, zstd or
# lz4 (PROVENANCE), and it must read to exactly what the plain tar reads
# to. For method 93 it is the stored twin, whose bytes are the data, and
# the frames the system's zstd wrote.

test_that("a tar compressed by gzip, zstd or lz4 reads to the plain tar's members", {
  for (f in names(codec_plain)) {
    plain <- archive_open(fixture(file.path("tar", f)))
    want <- archive_list(plain)
    files <- want$name[want$type == "file"]
    for (ext in codec_ext) {
      cf <- fixture(file.path("codecs", paste0(f, ".", ext)))
      for (src in list(cf, read_bytes(cf))) {
        info <- paste(f, ext, if (is.raw(src)) "raw" else "path")
        expect_identical(archive_format(src), "tar", info = info)
        z <- archive_open(src)
        expect_identical(archive_format(z), "tar", info = info)
        expect_identical(archive_list(z), want, info = info)
        for (m in files) {
          expect_identical(archive_read(z, m), archive_read(plain, m), info = paste(info, m))
        }
      }
    }
  }
})

test_that("every reader reads a compressed tar as it reads the plain one", {
  plain <- archive_open(fixture("tar/gnu-pax.tar"))
  l <- archive_list(plain)
  files <- l$name[l$type == "file"]
  for (ext in codec_ext) {
    z <- archive_open(fixture(paste0("codecs/gnu-pax.tar.", ext)))
    for (m in files) {
      got <- list()
      n <- archive_stream(z, m, function(x) got[[length(got) + 1L]] <<- x, chunk_size = 100)
      want <- archive_read(plain, m)
      expect_identical(n, as.double(length(want)), info = paste(ext, m))
      expect_identical(unlist(got), if (length(want)) want else NULL, info = paste(ext, m))
      # Every chunk but the last is whole.
      if (length(got) > 1) {
        expect_true(all(lengths(got)[-length(got)] == 100), info = paste(ext, m))
      }
    }
    # The text member read as text (hard.txt holds the bytes; GNU tar
    # sorted it first, so hello.txt is the link to it), and the members
    # extracted, which returns them in archive order.
    expect_identical(archive_read(z, "tree/hard.txt", as = "text"), "zuarchive tar fixture\n")
    ex <- withr::local_tempdir()
    paths <- archive_extract(z, ex, members = rev(files))
    expect_identical(paths, file.path(ex, files))
    for (m in files) {
      expect_identical(read_bytes(file.path(ex, m)), archive_read(plain, m), info = paste(ext, m))
    }
  }
  # Links come through too: the hard link is a copy of its target.
  skip_if_not(can_symlink())
  ex <- withr::local_tempdir()
  archive_extract(fixture("codecs/gnu-pax.tar.zst"), ex, links = TRUE)
  expect_identical(read_bytes(file.path(ex, "tree/hard.txt")), read_bytes(file.path(ex, "tree/hello.txt")))
  expect_symlink(file.path(ex, "tree/link"), "hello.txt")
})

test_that("the system tools' output now reads as the committed fixtures do", {
  # The fixtures are the tools' output when PROVENANCE was written; here
  # each tool on this machine compresses the plain tar again.
  plain_path <- fixture("tar/gnu-pax.tar")
  want <- archive_list(archive_open(plain_path))
  args <- list(gzip = c("-c"), zstd = c("-q", "-c"), lz4 = c("-q", "-c"))
  for (tool in names(args)) {
    exe <- system_tool(tool)
    out <- withr::local_tempfile()
    status <- system2(exe, c(args[[tool]], shQuote(plain_path)), stdout = out)
    expect_identical(status, 0L, info = tool)
    expect_identical(archive_format(out), "tar", info = tool)
    z <- archive_open(out)
    expect_identical(archive_list(z), want, info = tool)
    expect_identical(archive_read(z, "tree/data.bin"), archive_read(archive_open(plain_path), "tree/data.bin"))
  }
})

test_that("members and frames that follow one another read as their concatenation", {
  # gnu-two.tar.*: the two halves of gnu.tar each compressed on their own,
  # the outputs concatenated, which the tools decode to gnu.tar itself.
  plain <- archive_open(fixture("tar/gnu.tar"))
  want <- archive_list(plain)
  for (ext in codec_ext) {
    z <- archive_open(fixture(paste0("codecs/gnu-two.tar.", ext)))
    expect_identical(archive_list(z), want, info = ext)
    # data.bin starts in the first half and ends in the second.
    expect_identical(archive_read(z, "tree/data.bin"), archive_read(plain, "tree/data.bin"), info = ext)
  }
})

test_that("a compressed tar cut short is refused before any byte is handed over", {
  for (ext in codec_ext) {
    bytes <- read_bytes(fixture(paste0("codecs/gnu-pax.tar.", ext)))
    n <- length(bytes)
    # A cut in the codec's header, in the middle, and in each of the last
    # sixteen bytes (the checksums and end marks live there).
    for (cut in unique(c(5, 64, n %/% 2, n - 16:1))) {
      info <- paste(ext, cut)
      z <- archive_open(bytes[seq_len(cut)], format = "tar")
      expect_error(archive_list(z), class = "zuarchive_error_malformed", info = info)
      received <- 0
      err <- expect_error(
        archive_stream(z, "tree/data.bin", function(x) received <<- received + length(x)),
        class = "zuarchive_error_malformed",
        info = info
      )
      expect_identical(received, 0, info = info)
      ex <- withr::local_tempdir()
      expect_error(archive_extract(z, ex), class = "zuarchive_error_malformed", info = info)
      expect_identical(list.files(ex, all.files = TRUE, no.. = TRUE), character(), info = info)
    }
  }
})

test_that("a compressed tar whose checksum does not match is refused with _crc", {
  # The last four bytes are each stream's checksum: gzip's ISIZE follows
  # its CRC-32 (RFC 1952 2.3.1), so for gzip it is the eight before last.
  where <- list(gz = function(n) n - 7L, zst = function(n) n, lz4 = function(n) n)
  for (ext in codec_ext) {
    bytes <- read_bytes(fixture(paste0("codecs/gnu-pax.tar.", ext)))
    at <- where[[ext]](length(bytes))
    bytes[at] <- xor(bytes[at], as.raw(1))
    z <- archive_open(bytes, format = "tar")
    expect_error(archive_list(z), class = "zuarchive_error_crc", info = ext)
    received <- 0
    expect_error(
      archive_stream(z, "tree/hello.txt", function(x) received <<- received + length(x)),
      class = "zuarchive_error_crc",
      info = ext
    )
    expect_identical(received, 0, info = ext)
  }
})

test_that("bytes after the compressed stream are refused", {
  for (ext in codec_ext) {
    bytes <- read_bytes(fixture(paste0("codecs/gnu-pax.tar.", ext)))
    for (tail in list(charToRaw("junk"), raw(1), raw(600))) {
      z <- archive_open(c(bytes, tail), format = "tar")
      expect_error(archive_list(z), class = "zuarchive_error_malformed", info = paste(ext, length(tail)))
    }
  }
})

test_that("archive_format() names only a tar inside an outer compression", {
  gz <- function(bytes) {
    path <- withr::local_tempfile(fileext = ".gz", .local_envir = parent.frame(2))
    con <- gzfile(path, "wb")
    writeBin(bytes, con)
    close(con)
    path
  }
  # R's own gzip writer: a tar inside is a tar.
  expect_identical(archive_format(gz(read_bytes(fixture("tar/utils.tar")))), "tar")
  # A ZIP, a Compound File or text inside is nothing zuarchive reads.
  for (inner in c("zip-one.zip", "cfb-header.cfb", "random.bin")) {
    p <- gz(read_bytes(fixture(inner)))
    expect_identical(archive_format(p), NA_character_, info = inner)
    expect_identical(archive_format(read_bytes(p)), NA_character_, info = inner)
    expect_error(archive_open(p), class = "zuarchive_error_format", info = inner)
  }
  # A pre-POSIX tar has no magic number, compressed or not; format = "tar"
  # reads it either way.
  v7 <- read_bytes(gotar_dir("v7.tar"))
  p <- gz(v7)
  expect_identical(archive_format(p), NA_character_)
  expect_identical(archive_list(archive_open(p, format = "tar")), archive_list(archive_open(v7, format = "tar")))
  # A stream corrupt before its first block decodes is not a tar.
  bad <- read_bytes(fixture("codecs/gnu.tar.gz"))[1:12]
  expect_identical(archive_format(bad), NA_character_)
  # Whole streams of 262, 263 and 264 decoded bytes: ustar's magic ends at
  # 263 (offset 257 and six bytes), as for a plain tar in test-format.R.
  plain <- read_bytes(fixture("tar/utils.tar"))
  for (n in 262:264) {
    p <- gz(plain[seq_len(n)])
    want <- if (n < 263) NA_character_ else "tar"
    expect_identical(archive_format(p), want, info = n)
    expect_identical(archive_format(read_bytes(p)), want, info = n)
  }
})

test_that("a path handle notices its file turning into another compressed thing", {
  path <- withr::local_tempfile(fileext = ".tar.gz")
  file.copy(fixture("codecs/gnu.tar.gz"), path)
  z <- archive_open(path)
  expect_identical(nrow(archive_list(z)), 9L)
  # Another compression of a tar is still a tar.
  file.copy(fixture("codecs/utils.tar.zst"), path, overwrite = TRUE)
  expect_identical(archive_list(z), archive_list(archive_open(fixture("tar/utils.tar"))))
  # A gzip of something that is not a tar is not what the handle opened.
  con <- gzfile(path, "wb")
  writeBin(read_bytes(fixture("random.bin")), con)
  close(con)
  expect_error(archive_list(z), class = "zuarchive_error_format")
})

test_that("bzip2, xz and compress stay refused as _format, and gzip, zstd or lz4 junk as _malformed", {
  refused <- list(
    compress = as.raw(c(0x1f, 0x9d)), bzip2 = charToRaw("BZh"),
    xz = as.raw(c(0xfd, 0x37, 0x7a, 0x58, 0x5a, 0x00))
  )
  decoded <- list(
    gzip = as.raw(c(0x1f, 0x8b)), zstd = as.raw(c(0x28, 0xb5, 0x2f, 0xfd)),
    lz4 = as.raw(c(0x04, 0x22, 0x4d, 0x18))
  )
  for (m in names(c(refused, decoded))) {
    magic <- c(refused, decoded)[[m]]
    want <- if (m %in% names(refused)) "zuarchive_error_format" else "zuarchive_error_malformed"
    for (bytes in list(c(magic, as.raw(1:9)), c(magic, as.raw(rep(7, 2000))))) {
      err <- expect_error(archive_list(archive_open(bytes, format = "tar")), class = want, info = m)
      if (m %in% names(refused)) expect_match(conditionMessage(err), "bzip2, xz or compress")
    }
  }
})

test_that("a zstd ZIP member (method 93) reads to its stored twin's bytes", {
  zs <- fixture("codecs/zstd.zip")
  st <- fixture("codecs/zstd-stored.zip")
  for (src in list(zs, read_bytes(zs))) {
    z <- archive_open(src)
    s <- archive_open(st)
    lz <- archive_list(z)
    ls <- archive_list(s)
    expect_identical(lz$method, rep("zstd", 3))
    expect_identical(lz[c("name", "size", "mtime", "type", "encrypted")], ls[c("name", "size", "mtime", "type", "encrypted")])
    expect_true(lz$compressed[1] < lz$size[1])
    for (m in ls$name) {
      want <- archive_read(s, m)
      expect_identical(archive_read(z, m), want, info = m)
      got <- raw(0)
      n <- archive_stream(z, m, function(x) got <<- c(got, x), chunk_size = 333)
      expect_identical(got, want, info = m)
      expect_identical(n, as.double(length(want)), info = m)
    }
    ex <- withr::local_tempdir()
    archive_extract(z, ex)
    for (m in ls$name) {
      expect_identical(read_bytes(file.path(ex, m)), archive_read(s, m), info = m)
    }
  }
})

test_that("each method 93 payload is the frame the system's zstd decodes to the data", {
  exe <- system_tool("zstd")
  s <- archive_open(fixture("codecs/zstd-stored.zip"))
  for (m in c("text.txt", "random.bin")) {
    frame <- zstd_payload(m)
    src <- withr::local_tempfile()
    writeBin(frame, src)
    out <- withr::local_tempfile()
    expect_identical(system2(exe, c("-d", "-q", "-c", shQuote(src)), stdout = out), 0L)
    expect_identical(read_bytes(out), archive_read(s, m), info = m)
  }
})

test_that("a method 93 member that decodes past, or short of, its declared size is refused", {
  frame <- zstd_payload("text.txt")
  text <- archive_read(archive_open(fixture("codecs/zstd-stored.zip")), "text.txt")
  for (size in length(text) + c(-1L, 1L)) {
    bytes <- zip_build(list(zip_member("t.txt", text, payload = frame, method = 93, size = size, crc = crc32_bytes(text))))
    received <- 0
    err <- expect_error(
      archive_stream(archive_open(bytes), "t.txt", function(x) received <<- received + length(x), chunk_size = 64),
      class = "zuarchive_error_malformed",
      info = size
    )
    expect_true(received <= size, info = size)
    expect_identical(err$delivered, received, info = size)
  }
  # The frame cut short, and junk after it inside the member.
  for (payload in list(frame[-length(frame)], c(frame, charToRaw("junk")))) {
    bytes <- zip_build(list(zip_member("t.txt", text, payload = payload, method = 93)))
    expect_error(archive_read(archive_open(bytes), "t.txt"), class = "zuarchive_error_malformed")
  }
  # A wrong CRC-32 in the ZIP: the whole member is handed over, then _crc.
  bytes <- zip_build(list(zip_member("t.txt", text, payload = frame, method = 93, crc = 1)))
  got <- raw(0)
  expect_error(
    archive_stream(archive_open(bytes), "t.txt", function(x) got <<- c(got, x)),
    class = "zuarchive_error_crc"
  )
  expect_identical(got, text)
  # A payload that is not a frame at all (hostile/zstd.zip): never read as
  # stored.
  expect_error(archive_read(archive_open(hostile("zstd.zip")), "data.bin"), class = "zuarchive_error_malformed")
})

test_that("zstd frames that claim a large window around nothing are an empty tar, as zstd -d reads them", {
  # fuzz/zstd-window-*.tar.zst, found by tools/fuzz/tar.c on #36: two
  # empty frames, the first claiming a 40 MiB window. libzstd's default
  # ceiling (2^27) admits it and zstd -d writes nothing; the reader agrees,
  # under a max_total far below the window too, since nothing is decoded.
  # Nothing decoded holds no ustar magic, so the format is given.
  f <- fixture("fuzz/zstd-window-3f7e9df6.tar.zst")
  for (limits in list(archive_limits(), archive_limits(max_total = 1))) {
    z <- archive_open(f, format = "tar", limits = limits)
    expect_identical(nrow(archive_list(z)), 0L)
  }
  exe <- system_tool("zstd")
  out <- withr::local_tempfile()
  expect_identical(system2(exe, c("-d", "-q", "-c", shQuote(f)), stdout = out), 0L)
  expect_identical(file.size(out), 0)
})
