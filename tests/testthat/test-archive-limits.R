# archive_limits(): the values and ranges of design section 6, refused at
# each boundary, and the values C receives (read back from the handle's C
# struct, not from the R list).

test_that("the defaults are those design section 6 records", {
  expect_identical(
    unclass(archive_limits()),
    list(
      max_entries = 1e6,
      max_member = 2^30,
      max_total = 2^32,
      max_ratio = 1000,
      max_name = 4096
    )
  )
  expect_s3_class(archive_limits(), "zuarchive_limits")
})

test_that("every limit refuses NA, NaN, zero-length, wrong type and length", {
  bad <- list(
    NA,
    NA_real_,
    NA_integer_,
    NaN,
    numeric(),
    integer(),
    NULL,
    "1",
    TRUE,
    list(1),
    c(1, 2),
    as.complex(1),
    factor(1),
    matrix(1)
  )
  for (arg in names(limit_args())) {
    for (value in bad) {
      args <- setNames(list(value), arg)
      if (is.null(value)) {
        args <- setNames(list(NULL), arg)
      }
      err <- expect_error(
        do.call(archive_limits, args),
        class = "zuarchive_error_limit"
      )
      expect_identical(err$limit, arg)
      expect_s3_class(err, "zuarchive_error")
    }
  }
})

test_that("every limit refuses Inf, -Inf, negatives and zero", {
  for (arg in names(limit_args())) {
    for (value in list(Inf, -Inf, -1, -1L, 0, 0L)) {
      expect_error(
        do.call(archive_limits, setNames(list(value), arg)),
        class = "zuarchive_error_limit"
      )
    }
  }
})

test_that("every limit straddles its lower bound: 1 - eps, 1, 1 + step", {
  for (arg in names(limit_args())) {
    spec <- limit_args()[[arg]]
    below <- if (spec$whole) 0 else 1 - 2^-30
    above <- if (spec$whole) 2 else 1 + 2^-30
    expect_error(
      do.call(archive_limits, setNames(list(below), arg)),
      class = "zuarchive_error_limit"
    )
    expect_identical(do.call(archive_limits, setNames(list(1), arg))[[arg]], 1)
    expect_identical(
      do.call(archive_limits, setNames(list(above), arg))[[arg]],
      above
    )
  }
})

test_that("every limit straddles its upper bound: limit - 1, limit, limit + 1", {
  for (arg in names(limit_args())) {
    upper <- limit_args()[[arg]]$upper
    # Past 2^53 a double steps by 2, so 2^53 + 1 is 2^53 itself; the first
    # value above it is 2^53 + 2.
    step <- if (upper == 2^53) 2 else 1
    under <- do.call(archive_limits, setNames(list(upper - 1), arg))
    at <- do.call(archive_limits, setNames(list(upper), arg))
    expect_identical(under[[arg]], upper - 1)
    expect_identical(at[[arg]], upper)
    expect_error(
      do.call(archive_limits, setNames(list(upper + step), arg)),
      class = "zuarchive_error_limit"
    )
    # And C holds exactly what was given.
    expect_identical(limits_in_c(under)[[arg]], upper - 1)
    expect_identical(limits_in_c(at)[[arg]], upper)
  }
})

test_that("byte limits past .Machine$integer.max arrive in C unchanged", {
  big <- .Machine$integer.max + 1
  l <- archive_limits(max_member = big, max_total = big)
  expect_identical(limits_in_c(l)[["max_member"]], big)
  expect_identical(limits_in_c(l)[["max_total"]], big)
})

test_that("count limits refuse .Machine$integer.max + 1", {
  for (arg in c("max_entries", "max_ratio", "max_name")) {
    expect_error(
      do.call(archive_limits, setNames(list(.Machine$integer.max + 1), arg)),
      class = "zuarchive_error_limit"
    )
  }
})

test_that("whole-number limits refuse fractions; max_ratio accepts them", {
  for (arg in setdiff(names(limit_args()), "max_ratio")) {
    expect_error(
      do.call(archive_limits, setNames(list(1.5), arg)),
      class = "zuarchive_error_limit"
    )
  }
  expect_identical(archive_limits(max_ratio = 1.5)$max_ratio, 1.5)
  expect_identical(
    limits_in_c(archive_limits(max_ratio = 1.5))[["max_ratio"]],
    1.5
  )
})

test_that("integer input is accepted and held as a double", {
  l <- archive_limits(max_entries = 5L, max_name = 7L)
  expect_identical(l$max_entries, 5)
  expect_identical(l$max_name, 7)
})

test_that("every default arrives in C as given", {
  expect_identical(
    as.list(limits_in_c(archive_limits())),
    unclass(archive_limits())
  )
})

test_that("the limits arrive the same in a hostile session", {
  withr::local_options(OutDec = ",", scipen = -5, digits = 3)
  withr::local_locale(c(LC_NUMERIC = "C"))
  l <- archive_limits(max_member = 123456789, max_ratio = 12.345678)
  expect_identical(limits_in_c(l)[["max_member"]], 123456789)
  expect_identical(limits_in_c(l)[["max_ratio"]], 12.345678)
  # The refusal still names the bound in plain digits.
  err <- expect_error(
    archive_limits(max_member = 2^54),
    class = "zuarchive_error_limit"
  )
  expect_match(conditionMessage(err), "9007199254740992", fixed = TRUE)
})

test_that("limits print one per line, every digit shown in a hostile session", {
  expect_output(print(archive_limits()), "max_total +4294967296")
  withr::local_options(OutDec = ",", scipen = -5, digits = 3)
  expect_output(
    print(archive_limits(max_member = 123456789)),
    "max_member +123456789\n"
  )
  expect_output(
    print(archive_limits(max_ratio = 12.345678)),
    "max_ratio +12,345678\n"
  )
})

# ---- The limits on the ZIP path (roadmap Stage 2) ------------------------
#
# Each limit at limit - 1, limit and limit + 1, with stored and with DEFLATE
# members, through a raw handle and a path handle, and through every reader
# the limit applies to: the archive-wide limits (max_entries, max_name,
# max_total) refuse archive_list(), archive_read() and archive_stream()
# alike; the member limits (max_member, max_ratio) refuse reading the
# member, not listing it. One unit and one class throughout.

test_that("max_entries straddles the member count on the ZIP path", {
  data <- charToRaw("entry")
  for (codec in codecs) {
    bytes <- zip_build(lapply(1:3, function(i) {
      zip_member(paste0("m", i), data, codec)
    }))
    expect_limit(
      bytes,
      archive_limits(max_entries = 2),
      "m1",
      data,
      refused = all_readers,
      limit = "max_entries",
      info = codec
    )
    expect_limit(
      bytes,
      archive_limits(max_entries = 3),
      "m1",
      data,
      info = codec
    )
    expect_limit(
      bytes,
      archive_limits(max_entries = 4),
      "m1",
      data,
      info = codec
    )
  }
  # The bound itself: one entry under max_entries = 1, none refused.
  one <- zip_build(list(zip_member("m", data)))
  expect_limit(one, archive_limits(max_entries = 1), "m", data)
})

test_that("max_name straddles the stored name's bytes on the ZIP path", {
  data <- charToRaw("name")
  for (codec in codecs) {
    # Ten bytes, ASCII.
    bytes <- zip_build(list(zip_member("abcdef.txt", data, codec)))
    expect_limit(
      bytes,
      archive_limits(max_name = 9),
      "abcdef.txt",
      data,
      refused = all_readers,
      limit = "max_name",
      info = codec
    )
    expect_limit(
      bytes,
      archive_limits(max_name = 10),
      "abcdef.txt",
      data,
      info = codec
    )
    expect_limit(
      bytes,
      archive_limits(max_name = 11),
      "abcdef.txt",
      data,
      info = codec
    )
  }
  # The unit is bytes as stored, not characters: "caf\u00e9" is four
  # characters in five bytes of UTF-8, and a code page 437 name counts its
  # stored bytes (4 here), not the UTF-8 it decodes to (5).
  utf8 <- zip_build(list(zip_member("caf\u00e9", data, flags = 0x0800)))
  expect_limit(
    utf8,
    archive_limits(max_name = 4),
    "caf\u00e9",
    data,
    refused = all_readers,
    limit = "max_name"
  )
  expect_limit(utf8, archive_limits(max_name = 5), "caf\u00e9", data)
  cp437 <- zip_build(list(zip_member(as.raw(c(0x63, 0x61, 0x66, 0x82)), data)))
  expect_identical(archive_list(archive_open(cp437))$name, "caf\u00e9")
  expect_limit(
    cp437,
    archive_limits(max_name = 3),
    "caf\u00e9",
    data,
    refused = all_readers,
    limit = "max_name"
  )
  expect_limit(cp437, archive_limits(max_name = 4), "caf\u00e9", data)
})

test_that("max_total straddles the declared uncompressed bytes on the ZIP path", {
  data <- as.raw(rep(1:50, 1))
  for (codec in codecs) {
    bytes <- zip_build(list(
      zip_member("a", data, codec),
      zip_member("b", data, codec)
    ))
    expect_limit(
      bytes,
      archive_limits(max_total = 99),
      "a",
      data,
      refused = all_readers,
      limit = "max_total",
      info = codec
    )
    expect_limit(
      bytes,
      archive_limits(max_total = 100),
      "a",
      data,
      info = codec
    )
    expect_limit(
      bytes,
      archive_limits(max_total = 101),
      "a",
      data,
      info = codec
    )
  }
})

test_that("max_member straddles a member's uncompressed bytes on the ZIP path", {
  data <- as.raw(rep(0:9, 10))
  for (codec in codecs) {
    bytes <- zip_build(list(zip_member("m", data, codec)))
    expect_limit(
      bytes,
      archive_limits(max_member = 99),
      "m",
      data,
      refused = member_readers,
      limit = "max_member",
      info = codec
    )
    expect_limit(
      bytes,
      archive_limits(max_member = 100),
      "m",
      data,
      info = codec
    )
    expect_limit(
      bytes,
      archive_limits(max_member = 101),
      "m",
      data,
      info = codec
    )
  }
})

test_that("max_ratio straddles a member's uncompressed over compressed bytes on the ZIP path", {
  data <- raw(1000)
  bytes <- zip_build(list(zip_member("z", data, "deflate")))
  l <- archive_list(archive_open(bytes))
  u <- l$size
  c <- l$compressed
  expect_gt(u / c, 1)
  # One uncompressed byte under, at, and over the ratio the member has.
  expect_limit(
    bytes,
    archive_limits(max_ratio = (u - 1) / c),
    "z",
    data,
    refused = member_readers,
    limit = "max_ratio",
    info = "deflate"
  )
  expect_limit(
    bytes,
    archive_limits(max_ratio = u / c),
    "z",
    data,
    info = "deflate"
  )
  expect_limit(
    bytes,
    archive_limits(max_ratio = (u + 1) / c),
    "z",
    data,
    info = "deflate"
  )
  # A stored member's ratio is 1, the lowest max_ratio allows: read at
  # max_ratio = 1, and no value under it exists (archive_limits() refuses
  # one).
  stored <- zip_build(list(zip_member("s", data)))
  expect_limit(
    stored,
    archive_limits(max_ratio = 1),
    "s",
    data,
    info = "stored"
  )
  expect_error(
    archive_limits(max_ratio = 1 - 2^-30),
    class = "zuarchive_error_limit"
  )
})

test_that("limits meet: a member at max_member inside an archive at max_total reads", {
  data <- as.raw(rep(7, 64))
  bytes <- zip_build(list(
    zip_member("a", data, "deflate"),
    zip_member("b", data)
  ))
  at <- archive_limits(
    max_entries = 2,
    max_member = 64,
    max_total = 128,
    max_name = 1,
    max_ratio = 64 / archive_list(archive_open(bytes))$compressed[1]
  )
  expect_limit(bytes, at, "a", data)
  expect_limit(bytes, at, "b", data)
})

test_that("a member's limit refusal leaves the other members readable", {
  big <- as.raw(rep(1, 200))
  small <- charToRaw("ok")
  z <- archive_open(
    zip_build(list(zip_member("big", big), zip_member("small", small))),
    limits = archive_limits(max_member = 100)
  )
  expect_identical(archive_list(z)$size, c(200, 2))
  expect_error(archive_read(z, "big"), class = "zuarchive_error_limit")
  expect_identical(archive_read(z, "small"), small)
})

# ---- The Compound File path (roadmap Stage 4) ---------------------------
#
# The same limits, counted as design section 6 records for Compound Files:
# max_entries the storages and streams listed (the root not among them),
# max_name the bytes of a path as listed ("Root Entry/..."), max_total
# the declared bytes of all streams, all at open; max_member a stream's
# declared bytes, before it is read. Each on a mini stream (under 4096
# bytes) and on a regular one.

test_that("max_entries straddles the entries listed on the CFB path", {
  for (size in c(10, 5000)) {
    data <- as.raw(rep(1:250, length.out = size))
    # Three entries: a storage and two streams, one inside it.
    bytes <- cfb_build(list(a = data, "s/b" = as.raw(1:3)))
    for (n in 2:4) {
      expect_cfb_limit(
        bytes,
        archive_limits(max_entries = n),
        "Root Entry/a",
        data,
        refused = if (n < 3) c("list", "read", "stream"),
        limit = "max_entries",
        info = paste(size, n)
      )
    }
  }
})

test_that("max_name straddles a path's bytes on the CFB path", {
  data <- as.raw(1:10)
  # "Root Entry/s/abcdefghij": 23 bytes; and a name outside ASCII,
  # "Root Entry/\u00e9t\u00e9" (16 bytes in UTF-8, 14 UTF-16 code units):
  # the limit counts UTF-8 bytes.
  cases <- list(
    list(tree = list("s/abcdefghij" = data), member = "Root Entry/s/abcdefghij"),
    list(
      tree = list("\u00e9t\u00e9" = data),
      member = "Root Entry/\u00e9t\u00e9"
    )
  )
  for (case in cases) {
    len <- nchar(case$member, type = "bytes")
    bytes <- cfb_build(case$tree)
    for (n in len + (-1:1)) {
      expect_cfb_limit(
        bytes,
        archive_limits(max_name = n),
        case$member,
        data,
        refused = if (n < len) c("list", "read", "stream"),
        limit = "max_name",
        info = paste(case$member, n)
      )
    }
  }
})

test_that("max_total straddles the declared bytes of all streams on the CFB path", {
  for (sizes in list(c(60, 40), c(5000, 100))) {
    a <- as.raw(rep(1:250, length.out = sizes[1]))
    bytes <- cfb_build(list(
      a = a,
      "s/b" = as.raw(rep(7, sizes[2]))
    ))
    total <- sum(sizes)
    for (n in total + (-1:1)) {
      expect_cfb_limit(
        bytes,
        archive_limits(max_total = n),
        "Root Entry/a",
        a,
        refused = if (n < total) c("list", "read", "stream"),
        limit = "max_total",
        info = paste(total, n)
      )
    }
  }
})

test_that("max_member straddles a stream's declared bytes on the CFB path", {
  for (size in c(100, 5000)) {
    data <- as.raw(rep(1:250, length.out = size))
    bytes <- cfb_build(list(m = data, other = as.raw(1:3)))
    for (n in size + (-1:1)) {
      expect_cfb_limit(
        bytes,
        archive_limits(max_member = n),
        "Root Entry/m",
        data,
        refused = if (n < size) c("read", "stream"),
        limit = "max_member",
        info = paste(size, n)
      )
    }
    # The other stream still reads under the lowest of them.
    z <- archive_open(bytes, limits = archive_limits(max_member = size - 1))
    expect_identical(archive_read(z, "Root Entry/other"), as.raw(1:3))
  }
})

test_that("max_ratio does not bind on the CFB path: nothing is compressed", {
  # A Compound File stores its streams as they are, so every stream's ratio
  # is 1, which the lowest max_ratio allows.
  data <- as.raw(rep(0, 5000))
  bytes <- cfb_build(list(zeros = data))
  expect_cfb_limit(bytes, archive_limits(max_ratio = 1), "Root Entry/zeros",
                   data)
})

test_that("max_entries straddles the members listed on the tar path", {
  data <- as.raw(1:10)
  # Three members, counted after pax and GNU records are applied: the pax
  # header and the long-name record are not members.
  bytes <- tar_build(
    tar_entry("a", data),
    tar_pax(list(path = "b")), tar_entry("ignored", "b"),
    tar_gnu_long("c"), tar_entry("ignored", "c", format = "gnu")
  )
  for (n in 2:4) {
    expect_tar_limit(
      bytes,
      archive_limits(max_entries = n),
      "a",
      data,
      refused = if (n < 3) c("list", "read", "stream", "extract"),
      limit = "max_entries",
      info = n
    )
  }
})

test_that("max_name straddles a name's UTF-8 bytes on the tar path, from the ustar field, pax or GNU", {
  data <- as.raw(1:10)
  cases <- list(
    ustar = list(bytes = tar_build(tar_entry("abcdefghij", data)), member = "abcdefghij"),
    prefix = list(
      bytes = tar_build(tar_entry("fghij", data, prefix = "abcd")),
      member = "abcd/fghij"
    ),
    pax = list(
      bytes = tar_build(tar_pax(list(path = "été")), tar_entry("x", data)),
      member = "été"
    ),
    gnu = list(
      bytes = tar_build(tar_gnu_long(strrep("g", 150)), tar_entry("x", data, format = "gnu")),
      member = strrep("g", 150)
    )
  )
  for (case in names(cases)) {
    len <- nchar(cases[[case]]$member, type = "bytes")
    for (n in len + (-1:1)) {
      expect_tar_limit(
        cases[[case]]$bytes,
        archive_limits(max_name = n),
        cases[[case]]$member,
        data,
        refused = if (n < len) c("list", "read", "stream", "extract"),
        limit = "max_name",
        info = paste(case, n)
      )
    }
  }
})

test_that("max_total straddles the listed bytes of all members on the tar path", {
  for (sizes in list(c(60, 40), c(5000, 100))) {
    a <- as.raw(rep(1:250, length.out = sizes[1]))
    # A directory and a symbolic link count nothing.
    bytes <- tar_build(
      tar_entry("a", a),
      tar_entry("d/", type = "5"),
      tar_entry("l", type = "2", link = "a"),
      tar_entry("b", as.raw(rep(7, sizes[2])))
    )
    total <- sum(sizes)
    for (n in total + (-1:1)) {
      expect_tar_limit(
        bytes,
        archive_limits(max_total = n),
        "a",
        a,
        refused = if (n < total) c("list", "read", "stream", "extract"),
        limit = "max_total",
        info = paste(total, n)
      )
    }
  }
})

test_that("max_member straddles a member's bytes on the tar path", {
  for (size in c(100, 5000)) {
    data <- as.raw(rep(1:250, length.out = size))
    bytes <- tar_build(tar_entry("m", data), tar_entry("other", as.raw(1:3)))
    for (n in size + (-1:1)) {
      expect_tar_limit(
        bytes,
        archive_limits(max_member = n),
        "m",
        data,
        refused = if (n < size) c("read", "stream", "extract"),
        limit = "max_member",
        info = paste(size, n)
      )
    }
    z <- archive_open(bytes, limits = archive_limits(max_member = size - 1))
    expect_identical(archive_read(z, "other"), as.raw(1:3))
  }
})

test_that("max_ratio does not bind on the tar path: nothing is compressed", {
  data <- as.raw(rep(0, 5000))
  expect_tar_limit(tar_build(tar_entry("zeros", data)), archive_limits(max_ratio = 1), "zeros", data)
})

# ---- outer compression (roadmap Stage 6) ----------------------------------

test_that("max_total straddles the bytes an outer compression decodes to", {
  # Under gzip, zstd or lz4, max_total counts every byte the codec yields,
  # the tar's headers and padding included: utils.tar decodes to its own
  # size, more than its members' sizes add up to.
  d <- codec_decoded_size("utils.tar")
  members <- sum(archive_list(archive_open(fixture("tar/utils.tar")))$size)
  expect_true(members < d - 1)
  data <- archive_read(archive_open(fixture("tar/utils.tar")), "tree/data.bin")
  for (ext in codec_ext) {
    bytes <- read_bytes(fixture(paste0("codecs/utils.tar.", ext)))
    for (n in d + (-1:1)) {
      expect_tar_limit(
        bytes,
        archive_limits(max_total = n),
        "tree/data.bin",
        data,
        refused = if (n < d) c("list", "read", "stream", "extract"),
        limit = "max_total",
        info = paste(ext, n)
      )
    }
  }
})

test_that("max_ratio straddles the decoded over the compressed bytes of an outer compression", {
  # One decoded byte under, at and over the ratio the whole stream has:
  # the tar's size over the compressed file's.
  d <- codec_decoded_size("utils.tar")
  data <- archive_read(archive_open(fixture("tar/utils.tar")), "tree/data.bin")
  for (ext in codec_ext) {
    bytes <- read_bytes(fixture(paste0("codecs/utils.tar.", ext)))
    c <- length(bytes)
    for (k in -1:1) {
      expect_tar_limit(
        bytes,
        archive_limits(max_ratio = (d + k) / c),
        "tree/data.bin",
        data,
        refused = if (k < 0) c("list", "read", "stream", "extract"),
        limit = "max_ratio",
        info = paste(ext, k)
      )
    }
  }
})

test_that("an outer compression's bomb is refused by max_total and by max_ratio", {
  # 8 MiB of zeros behind one header, in about 8 KiB of gzip.
  path <- withr::local_tempfile(fileext = ".tar.gz")
  con <- gzfile(path, "wb", compression = 9)
  writeBin(tar_header("zeros", size = 8 * 1024 * 1024), con)
  zeros <- raw(1024 * 1024)
  for (i in 1:8) writeBin(zeros, con)
  writeBin(tar_end(), con)
  close(con)
  big <- .Machine$integer.max
  err <- expect_error(
    archive_list(archive_open(path, limits = archive_limits(max_total = 2^20, max_ratio = big))),
    class = "zuarchive_error_limit"
  )
  expect_identical(err$limit, "max_total")
  err <- expect_error(
    archive_list(archive_open(path, limits = archive_limits(max_total = 2^53, max_ratio = 100))),
    class = "zuarchive_error_limit"
  )
  expect_identical(err$limit, "max_ratio")
  # Under neither it reads.
  l <- archive_list(archive_open(path, limits = archive_limits(max_total = 2^53, max_ratio = big)))
  expect_identical(l$size, 8 * 1024 * 1024)
})

test_that("max_ratio straddles a method 93 member's declared bytes, as for DEFLATE", {
  z <- fixture("codecs/zstd.zip")
  l <- archive_list(archive_open(z))
  i <- match("text.txt", l$name)
  want <- archive_read(archive_open(fixture("codecs/zstd-stored.zip")), "text.txt")
  for (k in -1:1) {
    h <- archive_open(z, limits = archive_limits(max_ratio = (l$size[i] + k) / l$compressed[i]))
    if (k < 0) {
      err <- expect_error(archive_read(h, "text.txt"), class = "zuarchive_error_limit")
      expect_identical(err$limit, "max_ratio")
    } else {
      expect_identical(archive_read(h, "text.txt"), want, info = k)
    }
  }
})
