# The C interface (inst/include/zuarchive.h, roadmap Stage 7), through the
# table R_GetCCallable() resolves (helper-capi.R). The oracle is the R
# readers: every fixture is listed and read through both, and must give the
# same members, the same bytes, and, where R refuses, a status that
# abort_status() turns into the same condition class. The refusals and the
# lifecycle of an archive are ctest/test_capi.c's, with no R.

test_that("the registered table is the static one, at ABI version 1", {
  t <- .Call(C_zuarchive_capi_table)
  info <- t[[1]]
  expect_identical(info[[1]], 1L) # ZUARCHIVE_ABI_VERSION
  expect_identical(info[[2]], info[[5]]) # struct_size is sizeof the table
  expect_identical(info[[3]], 1L) # the callable serves zuarchive_static_api()
  expect_identical(info[[4]], 1L) # versions 0 and 2 are refused (NULL)
})

test_that("the C interface's default limits are archive_limits()'", {
  t <- .Call(C_zuarchive_capi_table)
  expect_identical(t[[2]], unname(limits_vector(archive_limits())))
})

test_that("the C interface lists every fixture as archive_list() does", {
  files <- capi_fixtures()
  expect_gt(length(files), 100L)
  # One record per fixture and one expectation over them all: the same
  # comparisons, without testthat's per-expectation cost, which was most
  # of the suite's time under valgrind (#12). A difference names its file.
  got_all <- want_all <- got_mtime <- want_mtime <- list()
  for (f in files) {
    key <- paste0(basename(dirname(f)), "/", basename(f))
    want <- tryCatch(archive_list(archive_open(f)),
                     error = function(e) class(e)[[1L]])
    got <- capi(read_bytes(f), mode = "list")
    if (is.character(want)) {
      fmt <- tryCatch(archive_format(f), error = function(e) NA)
      got_all[[key]] <- list(
        refused = !identical(got$status, "ZUAR_OK"),
        class = capi_class(got$status, if (is.na(fmt)) "zip" else fmt)
      )
      want_all[[key]] <- list(refused = TRUE, class = want)
      next
    }
    got_all[[key]] <- list(
      status = got$status, name = got$name, size = got$size,
      compressed = got$compressed, type = capi_types[got$type]
    )
    got_mtime[[key]] <- got$mtime
    want_mtime[[key]] <- as.double(want$mtime)
    want_all[[key]] <- list(
      status = "ZUAR_OK", name = want$name, size = as.double(want$size),
      compressed = as.double(want$compressed), type = want$type
    )
  }
  expect_identical(got_all, want_all)
  expect_equal(got_mtime, want_mtime)
})

test_that("the C interface reads and streams every member as archive_read() does", {
  files <- capi_fixtures()
  checked <- 0L
  for (f in files) {
    z <- tryCatch(archive_open(f), error = function(e) NULL)
    lst <- if (is.null(z)) NULL else tryCatch(archive_list(z), error = function(e) NULL)
    if (is.null(lst)) {
      next
    }
    fmt <- archive_format(z)
    if (is.na(fmt)) fmt <- "zip"
    bytes <- read_bytes(f)
    # One expectation per fixture over a record per member, as in
    # test-pull.R (#12).
    got_f <- want_f <- list()
    for (name in unique(lst$name[nzchar(lst$name)])) {
      want <- r_read(z, name)
      whole <- capi(bytes, name)
      streamed <- capi(bytes, name, mode = "stream", chunk = 7)
      if (is.character(want)) {
        got_f[[name]] <- list(capi_class(whole$status, fmt),
                              capi_class(streamed$status, fmt))
        want_f[[name]] <- list(want, want)
        next
      }
      checked <- checked + 1L
      # Every chunk but the last is exactly 7 bytes.
      got_f[[name]] <- list(
        whole_status = whole$status, whole_bytes = whole$bytes,
        streamed_status = streamed$status, streamed_bytes = streamed$bytes,
        delivered = streamed$delivered, chunks = streamed$chunks,
        ragged = streamed$ragged
      )
      want_f[[name]] <- list(
        whole_status = "ZUAR_OK", whole_bytes = want,
        streamed_status = "ZUAR_OK", streamed_bytes = want,
        delivered = as.double(length(want)),
        chunks = as.double(ceiling(length(want) / 7)), ragged = FALSE
      )
    }
    expect_identical(got_f, want_f, info = f)
  }
  expect_gt(checked, 200L)
})

test_that("an archive opened from a path reads what one opened from bytes does", {
  for (f in c(fixture("zip-one.zip"), fixture("cfb/v4-tree.cfb"),
              fixture("tar-gnu.tar"), fixture("codecs/gnu.tar.zst"))) {
    lst <- archive_list(archive_open(f))
    name <- lst$name[lst$type == "file"][[1L]]
    from_path <- capi(normalizePath(f), name)
    expect_identical(from_path$status, "ZUAR_OK", info = f)
    expect_identical(from_path$bytes, capi(read_bytes(f), name)$bytes)
    expect_identical(from_path$bytes, archive_read(archive_open(f), name))
  }
  missing <- capi(file.path(tempdir(), "no-such-archive.zip"), "x")
  expect_identical(missing$status, "ZUAR_E_OPEN")
})

test_that("cfb_stream() reads a stream by its path below the root entry", {
  for (f in c(fixture("cfb/v3-tree.cfb"), fixture("cfb/v4-tree.cfb"),
              fixture("cfb/zuxlsx/encrypted-agile.xlsx"))) {
    z <- archive_open(f)
    lst <- archive_list(z)
    root <- sub("/.*$", "", lst$name[[1L]])
    bytes <- read_bytes(f)
    for (name in lst$name[lst$type == "file"]) {
      want <- r_read(z, name)
      below <- substring(name, nchar(root) + 2L)
      got <- capi(bytes, below, mode = "cfb")
      if (is.character(want)) {
        expect_identical(capi_class(got$status, "cfb"), want, info = name)
      } else {
        expect_identical(got$status, "ZUAR_OK", info = name)
        expect_identical(got$bytes, want, info = name)
      }
    }
    # The full path, root included, is not a path below the root.
    expect_identical(capi(bytes, lst$name[[1L]], mode = "cfb")$status,
                     "ZUAR_E_NO_MEMBER")
  }
  # zuxlsx's streams, by the names zuxlsx asks for.
  enc <- read_bytes(fixture("cfb/zuxlsx/two-sheets-encrypted.xlsx"))
  info <- capi(enc, "EncryptionInfo", mode = "cfb")
  pkg <- capi(enc, "EncryptedPackage", mode = "cfb")
  expect_identical(info$status, "ZUAR_OK")
  expect_identical(length(info$bytes), 1441L)
  expect_identical(pkg$status, "ZUAR_OK")
  expect_identical(length(pkg$bytes), 4424L)
  # Byte for byte, not as [MS-CFB] 2.6.4 compares (zuxlsx's cfb.c folds
  # case; design section 5).
  expect_identical(capi(enc, "encryptioninfo", mode = "cfb")$status,
                   "ZUAR_E_NO_MEMBER")
  # Not a Compound File: refused before any name is looked at.
  expect_identical(
    capi(read_bytes(fixture("zip-one.zip")), "hello.txt", mode = "cfb")$status,
    "ZUAR_E_ARG"
  )
})

test_that("max_member binds the C interface at limit - 1, limit and limit + 1", {
  cases <- list(
    list(fixture("cfb/v3-tree.cfb"), "Root Entry/WordDocument", 10000),
    list(fixture("zip-one.zip"), "hello.txt", 18),
    list(fixture("tar-ustar.tar"), "hello.txt", 18),
    list(fixture("codecs/gnu.tar.gz"), NULL, NULL)
  )
  gz <- archive_list(archive_open(fixture("codecs/gnu.tar.gz")))
  gz <- gz[gz$type == "file" & gz$size > 1, ][1L, ]
  cases[[4]][[2]] <- gz$name
  cases[[4]][[3]] <- gz$size
  for (case in cases) {
    bytes <- read_bytes(case[[1]])
    size <- case[[3]]
    at <- function(n, mode) {
      capi(bytes, case[[2]], mode = mode, chunk = 4096,
           limits = archive_limits(max_member = n))$status
    }
    for (mode in c("read", "stream", "pull")) {
      expect_identical(at(size - 1, mode), "ZUAR_E_LIMIT_MEMBER",
                       info = c(case[[1]], mode))
      expect_identical(at(size, mode), "ZUAR_OK", info = c(case[[1]], mode))
      expect_identical(at(size + 1, mode), "ZUAR_OK", info = c(case[[1]], mode))
    }
  }
  expect_identical(
    capi(read_bytes(fixture("cfb/v3-tree.cfb")), "WordDocument", mode = "cfb",
         limits = archive_limits(max_member = 9999))$status,
    "ZUAR_E_LIMIT_MEMBER"
  )
})

test_that("max_entries binds an archive opened through the C interface", {
  bytes <- read_bytes(fixture("cfb/v3-tree.cfb"))
  n <- nrow(archive_list(archive_open(bytes)))
  at <- function(k) {
    capi(bytes, mode = "list", limits = archive_limits(max_entries = k))$status
  }
  expect_identical(at(n - 1), "ZUAR_E_LIMIT_ENTRIES")
  expect_identical(at(n), "ZUAR_OK")
  expect_identical(at(n + 1), "ZUAR_OK")
})
