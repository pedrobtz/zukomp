# The hostile corpus (tests/testthat/fixtures-archive/hostile/, written by
# tools/zuar/fixtures/make-fixtures.R, which says what rule each breaks): every
# fixture refused with its subclass of design section 6, at the step where
# the refusal belongs, with nothing handed over that the archive does not
# hold.

test_that("every hostile fixture is covered here", {
  expect_setequal(
    list.files(test_path("fixtures-archive", "hostile")),
    c(names(hostile_cases), names(hostile_cfb_cases), names(hostile_tar_cases))
  )
})

test_that("every hostile fixture is refused with its subclass", {
  for (file in names(hostile_cases)) {
    case <- hostile_cases[[file]]
    for (src in list(hostile(file), read_bytes(hostile(file)))) {
      z <- archive_open(src, format = "zip")
      if (case$list != "ok") {
        err <- expect_error(
          archive_list(z),
          class = paste0("zuarchive_error_", case$list),
          info = file
        )
        expect_s3_class(err, "zuarchive_error")
        # Every reader checks the archive first.
        expect_error(
          archive_read(z, "a.txt"),
          class = paste0("zuarchive_error_", case$list)
        )
        next
      }
      expect_true(case$member %in% archive_list(z)$name, info = file)
      out <- "untouched"
      err <- expect_error(
        out <- archive_read(z, case$member),
        class = paste0("zuarchive_error_", case$read),
        info = file
      )
      expect_identical(out, "untouched", info = file)
      expect_identical(err$member, case$member)
      if (!is.null(case$limit)) expect_identical(err$limit, case$limit)
    }
  }
})

test_that("what archive_stream() hands over before a refusal is no more than the archive declares", {
  for (file in names(hostile_cases)) {
    case <- hostile_cases[[file]]
    if (case$list != "ok") {
      next
    }
    z <- archive_open(hostile(file), format = "zip")
    declared <- archive_list(z)$size[match(case$member, archive_list(z)$name)]
    for (size in c(1, 100, 65536)) {
      received <- 0
      err <- expect_error(
        archive_stream(
          z,
          case$member,
          function(chunk) received <<- received + length(chunk),
          chunk_size = size
        ),
        class = paste0("zuarchive_error_", case$read),
        info = file
      )
      expect_identical(err$delivered, received, info = file)
      if (case$read == "crc") {
        # A CRC is known at the end only: all of it was handed over.
        expect_identical(received, declared)
      } else {
        # Refused before any byte (limit, encryption, method, duplicate,
        # local header), or stopped part-way (corrupt data): never past the
        # declared size.
        expect_lte(received, declared)
      }
    }
  }
})

test_that("the honest zip bomb is refused before anything is inflated, and read under a looser limit", {
  z <- archive_open(hostile("bomb-ratio.zip"))
  l <- archive_list(z)
  ratio <- l$size / l$compressed
  expect_gt(ratio, 1000)
  received <- 0
  err <- expect_error(
    archive_stream(z, "zeros", function(chunk) {
      received <<- received + length(chunk)
    }),
    class = "zuarchive_error_limit"
  )
  expect_identical(received, 0)
  expect_identical(err$delivered, 0)
  loose <- archive_open(
    hostile("bomb-ratio.zip"),
    limits = archive_limits(max_ratio = 1100)
  )
  expect_identical(archive_read(loose, "zeros"), raw(2^22))
})

test_that("the lying zip bomb stops at its declared size", {
  z <- archive_open(hostile("bomb-size.zip"))
  expect_identical(archive_list(z)$size, 1000)
  # With the ratio limit out of the way, inflating runs into the declared
  # size and stops there.
  z <- archive_open(
    hostile("bomb-size.zip"),
    limits = archive_limits(max_ratio = .Machine$integer.max)
  )
  received <- 0
  err <- expect_error(
    archive_stream(
      z,
      "zeros",
      function(chunk) received <<- received + length(chunk),
      chunk_size = 1
    ),
    class = "zuarchive_error_malformed"
  )
  expect_lte(received, 1000)
  expect_identical(err$delivered, received)
})

test_that("encrypted members are listed as encrypted", {
  expect_identical(
    archive_list(archive_open(hostile("zipcrypto.zip")))$encrypted,
    TRUE
  )
  expect_identical(
    archive_list(archive_open(hostile("aes.zip")))$encrypted,
    TRUE
  )
  expect_identical(archive_list(archive_open(hostile("aes.zip")))$method, "aes")
  expect_identical(
    archive_list(archive_open(hostile("zstd.zip")))$method,
    "zstd"
  )
})

test_that("strong encryption, the masked central directory and patch data are refused", {
  text <- charToRaw("x")
  # Flag bit 6: strong encryption (APPNOTE.TXT 4.4.4).
  z <- archive_open(zip_build(list(zip_member("s", text, flags = 0x0040))))
  expect_identical(archive_list(z)$encrypted, TRUE)
  expect_error(archive_read(z, "s"), class = "zuarchive_error_encrypted")
  # Flag bit 13: the central directory is encrypted; miniz refuses the
  # archive (APPNOTE.TXT 4.4.4, 7.3).
  z <- archive_open(zip_build(list(zip_member("s", text, flags = 0x2000))))
  expect_error(archive_list(z), class = "zuarchive_error_encrypted")
  # Flag bit 5: compressed patched data, which needs the file it patches.
  z <- archive_open(zip_build(list(zip_member("s", text, flags = 0x0020))))
  expect_error(archive_read(z, "s"), class = "zuarchive_error_format")
})

test_that("a stored member whose two sizes differ is refused", {
  m <- zip_member("s", charToRaw("abc"), size = 4)
  expect_error(
    archive_list(archive_open(zip_build(list(m)))),
    class = "zuarchive_error_malformed"
  )
})

test_that("a local header whose name and extra run into the next member is refused", {
  a <- zip_member("a", charToRaw("aaaa"), local_extra = raw(0))
  b <- zip_member("b", charToRaw("bbbb"))
  bytes <- zip_build(list(a, b))
  # Make a's local extra length claim 20 bytes, which runs into b.
  bytes[29:30] <- le16(20)
  z <- archive_open(bytes)
  expect_identical(archive_list(z)$name, c("a", "b"))
  expect_error(archive_read(z, "a"), class = "zuarchive_error_malformed")
  expect_identical(archive_read(z, "b"), charToRaw("bbbb"))
})

test_that("a member corrupt part-way stops a chunked stream at its last whole chunk", {
  z <- archive_open(hostile("truncated-deflate.zip"))
  delivered <- function(size) {
    got <- raw(0)
    err <- expect_error(
      archive_stream(
        z,
        "cut.txt",
        function(chunk) got <<- c(got, chunk),
        chunk_size = size
      ),
      class = "zuarchive_error_malformed"
    )
    expect_identical(err$delivered, as.double(length(got)))
    got
  }
  one <- delivered(1)
  expect_gt(length(one), 0)
  for (size in c(7, 100)) {
    got <- delivered(size)
    # Whole chunks only: a prefix of the byte-at-a-time bytes, less than a
    # chunk short of them.
    expect_equal(length(got) %% size, 0)
    expect_lt(length(one) - length(got), size)
    expect_identical(got, one[seq_along(got)])
  }
})

test_that("a compressed size that runs into the next member or the central directory is refused at open", {
  # At open the local name's length is not known yet, so the check is the
  # fixed 30-byte header plus the compressed size; the bytes of the name
  # are checked when the member is read. A one-byte name ("a") leaves one
  # byte of slack: compressed + 1 still opens, compressed + 2 does not.
  for (codec in c("stored", "deflate")) {
    a <- zip_member("a", charToRaw("aaaa"), codec)
    b <- zip_member("b", charToRaw("bbbb"), codec)
    grow <- function(m, by) {
      m$compressed <- m$compressed + by
      # A stored member's two sizes must agree, or that check refuses first.
      if (codec == "stored") {
        m$size <- m$size + by
      }
      m
    }
    expect_identical(
      archive_read(archive_open(zip_build(list(a, b))), "a"),
      charToRaw("aaaa")
    )
    for (members in list(list(grow(a, 1), b), list(a, grow(b, 1)))) {
      z <- archive_open(zip_build(members))
      expect_identical(archive_list(z)$name, c("a", "b"), info = codec)
    }
    for (members in list(list(grow(a, 2), b), list(a, grow(b, 2)))) {
      z <- archive_open(zip_build(members))
      expect_error(
        archive_list(z),
        class = "zuarchive_error_malformed",
        info = codec
      )
      expect_error(
        archive_read(z, "b"),
        class = "zuarchive_error_malformed",
        info = codec
      )
    }
    # compressed + 1 opens, and reading the grown member is refused: its
    # data would run into the next header or the central directory.
    z <- archive_open(zip_build(list(grow(a, 1), b)))
    expect_error(
      archive_read(z, "a"),
      class = "zuarchive_error_malformed",
      info = codec
    )
    expect_identical(archive_read(z, "b"), charToRaw("bbbb"))
  }
})

test_that("a DEFLATE stream that ends short of its declared size hands over whole chunks only", {
  # Found by tools/fuzz/zip.c: the stream ends cleanly one byte short of
  # the declared size, and the last, short chunk was handed over before
  # the refusal.
  data <- as.raw(rep(0:255, 4))
  m <- zip_member("short", data[-1024], "deflate", size = 1024)
  z <- archive_open(zip_build(list(m)))
  for (size in c(1, 7, 100)) {
    got <- raw(0)
    err <- expect_error(
      archive_stream(
        z,
        "short",
        function(chunk) got <<- c(got, chunk),
        chunk_size = size
      ),
      class = "zuarchive_error_malformed"
    )
    expect_identical(err$delivered, as.double(length(got)))
    expect_equal(length(got) %% size, 0)
    expect_lt(1023 - length(got), size)
    expect_identical(got, data[seq_along(got)])
  }
})

test_that("a DEFLATE member smaller than the chunk, refused once its declared size is reached, hands over nothing", {
  # Found by tools/fuzz/zip.c (main, 2026-12-02): the chunk buffer was cut
  # to the member's declared size, so reaching that size handed the member
  # over as a whole chunk before the stream was refused. RFC 1951 3.2.3-4:
  # "bad" is a non-final stored block of its 6 bytes, then a block of the
  # reserved type 11; "over" inflates to 12 bytes against 6 declared.
  data <- charToRaw("abcdef")
  bad <- c(as.raw(c(0x00, 0x06, 0x00, 0xf9, 0xff)), data, as.raw(0x07))
  z <- archive_open(zip_build(list(
    zip_member("bad", data, "deflate", payload = bad),
    zip_member("over", charToRaw("abcdefabcdef"), "deflate", size = 6)
  )))
  for (name in c("bad", "over")) {
    for (size in c(6, 7, 100)) {
      got <- raw(0)
      err <- expect_error(
        archive_stream(z, name, function(chunk) got <<- c(got, chunk), chunk_size = size),
        class = "zuarchive_error_malformed"
      )
      info <- sprintf("%s, chunk_size %d", name, size)
      expect_identical(err$delivered, as.double(length(got)), info = info)
      # Whole chunks of `size` only: a 6-byte member has none of 7 or 100.
      expect_identical(length(got) %% size, 0, info = info)
      expect_identical(got, data[seq_along(got)], info = info)
    }
    expect_error(archive_read(z, name), class = "zuarchive_error_malformed")
  }
})

test_that("the fuzz inputs whose short member overran are refused with whole chunks only", {
  for (f in list.files(test_path("fixtures-archive", "fuzz"), pattern = "^overrun-", full.names = TRUE)) {
    z <- archive_open(f)
    name <- archive_list(z)$name[[1]]
    for (size in c(1, 7)) {
      got <- raw(0)
      err <- expect_error(
        archive_stream(z, name, function(chunk) got <<- c(got, chunk), chunk_size = size),
        class = "zuarchive_error_malformed"
      )
      info <- sprintf("%s, chunk_size %d", basename(f), size)
      expect_identical(err$delivered, as.double(length(got)), info = info)
      expect_identical(length(got) %% size, 0, info = info)
    }
  }
})

# ---- Compound File (roadmap Stage 4) ----------------------------------

test_that("every hostile Compound File is refused with its subclass", {
  for (file in names(hostile_cfb_cases)) {
    case <- hostile_cfb_cases[[file]]
    for (src in list(hostile(file), read_bytes(hostile(file)))) {
      z <- archive_open(src, format = "cfb")
      if (case$list != "ok") {
        expect_error(
          archive_list(z),
          class = paste0("zuarchive_error_", case$list),
          info = file
        )
        # Every reader walks the whole tree first.
        expect_error(
          archive_read(z, "Root Entry/a"),
          class = paste0("zuarchive_error_", case$list),
          info = file
        )
        next
      }
      l <- archive_list(z)
      member <- paste0("Root Entry/", case$member)
      expect_true(member %in% l$name, info = file)
      out <- "untouched"
      err <- expect_error(
        out <- archive_read(z, member),
        class = paste0("zuarchive_error_", case$read),
        info = file
      )
      expect_identical(out, "untouched", info = file)
      expect_identical(err$member, member)
      # The damage is to one stream: another still reads, whole.
      intact <- paste0("Root Entry/", case$intact)
      expect_length(
        archive_read(z, intact),
        l$size[l$name == intact]
      )
    }
  }
})

test_that("olefile refuses the hostile Compound Files too, but for those design section 7 lists", {
  # The reference reader's view of the corpus: each file is broken by its
  # account as well as zuarchive's, so the fixtures test what they say.
  # Where olefile reads on, it hands back bytes it never checked (a chain
  # that loops is read round the loop) or names zuarchive refuses; design
  # section 7 lists these.
  python <- olefile_python()
  olefile_reads <- c(
    "cfb-dir-loop.cfb", "cfb-fat-count.cfb", "cfb-fat-loop.cfb",
    "cfb-minifat-cycle.cfb", "cfb-nul-name.cfb", "cfb-slash-name.cfb"
  )
  for (file in names(hostile_cfb_cases)) {
    got <- olefile_read(hostile(file), python, md5 = TRUE)
    refused <- is.null(got) || any(vapply(got$data, is.null, NA))
    expect_identical(refused, !file %in% olefile_reads, info = file)
  }
})

test_that("every hostile tar archive is refused with its subclass, and extracts nothing", {
  for (file in names(hostile_tar_cases)) {
    case <- hostile_tar_cases[[file]]
    for (src in list(hostile(file), read_bytes(hostile(file)))) {
      z <- archive_open(src, format = "tar")
      if (case$list != "ok") {
        expect_error(
          archive_list(z),
          class = paste0("zuarchive_error_", case$list),
          info = file
        )
        expect_error(
          archive_read(z, "good.txt"),
          class = paste0("zuarchive_error_", case$list),
          info = file
        )
        received <- 0
        err <- expect_error(
          archive_stream(z, "good.txt", function(x) received <<- received + length(x)),
          class = paste0("zuarchive_error_", case$list),
          info = file
        )
        expect_identical(received, 0)
        expect_error(
          archive_extract(z, withr::local_tempdir()),
          class = paste0("zuarchive_error_", case$list),
          info = file
        )
        next
      }
      expect_true(case$member %in% archive_list(z)$name, info = file)
      if (case$read == "ok") {
        expect_type(archive_read(z, case$member), "raw")
      } else {
        out <- "untouched"
        err <- expect_error(
          out <- archive_read(z, case$member),
          class = paste0("zuarchive_error_", case$read),
          info = file
        )
        expect_identical(out, "untouched")
        expect_identical(err$member, case$member)
      }
      # Refused under either `links`, before anything is written: the
      # directory extracted into stays empty and nothing lands beside it.
      for (links in c(FALSE, TRUE)) {
        parent <- withr::local_tempdir()
        exdir <- file.path(parent, "out")
        expect_error(
          archive_extract(z, exdir, links = links),
          class = paste0("zuarchive_error_", case$extract),
          info = paste(file, links)
        )
        expect_identical(list.files(parent, recursive = TRUE, all.files = TRUE), character(0))
      }
    }
  }
})

test_that("Compound File streams sharing sectors are refused as _malformed at open, as overlapping ZIP members are (#53)", {
  # Two streams of 10200 bytes (regular sectors) and two of 100 (mini
  # sectors), then pointed at one another's bytes. Each alias would read
  # another stream's bytes (N aliases of S bytes give N x S of output),
  # so the file is refused before any stream is read, from memory and
  # from a path alike.
  big <- as.raw(rep(1:255, 40))
  x <- cfb_build(list(A = big, B = as.raw(rep(7, 10200)), m = as.raw(1:100), n = as.raw(101:200)))
  at <- function(bytes, name) cfb_entry_at(bytes, name)
  start <- function(bytes, name) cfb_le32(bytes, at(bytes, name) + 0x74)
  # The unpatched file reads, so each patch below is what is refused.
  z <- archive_open(x)
  expect_identical(archive_read(z, "Root Entry/B"), as.raw(rep(7, 10200)))
  cases <- list(
    # B starts where A starts.
    same_start = cfb_put32(x, at(x, "B") + 0x74, start(x, "A")),
    # B joins A's chain five sectors in, and is short enough to end there.
    joins = local({
      y <- cfb_put32(x, at(x, "B") + 0x74, start(x, "A") + 5)
      cfb_put32(y, at(y, "B") + 0x78, 4096)
    }),
    # n starts at m's mini sector.
    mini = cfb_put32(x, at(x, "n") + 0x74, start(x, "m")),
    # B starts in the directory's own chain.
    directory = local({
      y <- cfb_put32(x, at(x, "B") + 0x74, cfb_le32(x, 0x30))
      cfb_put32(y, at(y, "B") + 0x78, 4096)
    })
  )
  for (name in names(cases)) {
    path <- withr::local_tempfile(fileext = ".cfb")
    writeBin(cases[[name]], path)
    for (src in list(cases[[name]], path)) {
      expect_error(archive_list(archive_open(src)), class = "zuarchive_error_malformed", info = name)
      expect_error(
        archive_read(archive_open(src), "Root Entry/A"),
        class = "zuarchive_error_malformed",
        info = name
      )
    }
    # The C interface refuses it at open too.
    expect_identical(
      capi(cases[[name]], mode = "list")$status,
      "ZUAR_E_MALFORMED",
      info = name
    )
  }
})
