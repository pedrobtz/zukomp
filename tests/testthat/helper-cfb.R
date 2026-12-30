# Helpers of the Compound File reader's tests (test-cfb.R, test-hostile.R,
# test-limits.R), here rather than at file scope so the suite runs
# shuffled.

cfb_fixture <- function(name) test_path("fixtures-archive", "cfb", name)

# Every Compound File the differential reads: the two trees written in
# each version, and zuxlsx's OLE2 fixtures (two of them by
# msoffcrypto-tool, a writer that is not this package's).
cfb_corpus <- function() {
  c(
    cfb_fixture(c("v3-tree.cfb", "v4-tree.cfb")),
    list.files(cfb_fixture("zuxlsx"), full.names = TRUE)
  )
}

# A Python with olefile, the reference reader (design section 7): the one
# ZUARCHIVE_PYTHON names, or python3 on the PATH. Without one the test is
# skipped, unless ZUARCHIVE_SYSTEM_TOOLS is "required" (the coverage job,
# which installs python3-olefile), where that is a failure.
olefile_python <- function() {
  py <- Sys.getenv("ZUARCHIVE_PYTHON")
  if (!nzchar(py)) {
    py <- Sys.which("python3")[[1L]]
  }
  ok <- nzchar(py) && identical(
    suppressWarnings(system2(
      py,
      c("-I", "-c", shQuote("import olefile")),
      stdout = FALSE,
      stderr = FALSE
    )),
    0L
  )
  if (!ok) {
    if (identical(Sys.getenv("ZUARCHIVE_SYSTEM_TOOLS"), "required")) {
      stop("Python with olefile is required here but not found")
    }
    skip("Python with olefile is not available (set ZUARCHIVE_PYTHON)")
  }
  unname(py)
}

hex_raw <- function(h) {
  if (!nzchar(h)) {
    return(raw(0))
  }
  n <- nchar(h)
  as.raw(strtoi(substring(h, seq(1L, n, 2L), seq(2L, n, 2L)), 16L))
}

# What olefile reads in the file at `path`: a data frame sorted by name,
# with olefile-dump.py's columns; `data` is a list, NULL where olefile
# refused the stream. NULL when olefile cannot open the file at all.
olefile_read <- function(path, python = olefile_python(), md5 = FALSE) {
  out <- system2(
    python,
    c(
      "-I",
      shQuote(test_path("olefile-dump.py")),
      shQuote(path),
      if (md5) "md5"
    ),
    stdout = TRUE
  )
  if (identical(out, "OPEN-ERR")) {
    return(NULL)
  }
  fields <- strsplit(out, "\t", fixed = TRUE)
  field <- function(k) {
    vapply(fields, function(f) if (length(f) >= k) f[[k]] else "", "")
  }
  # A NUL in a name (which zuarchive refuses) is shown as "\\0".
  name <- vapply(field(1), function(h) {
    r <- hex_raw(h)
    rawToChar(unlist(lapply(r, function(b) {
      if (b == 0) charToRaw("\\0") else b
    })))
  }, "")
  Encoding(name) <- "UTF-8"
  df <- data.frame(
    name = name,
    type = c("1" = "directory", "2" = "file")[field(2)],
    size = as.numeric(field(3)),
    mtime = suppressWarnings(as.numeric(field(4))),
    stringsAsFactors = FALSE,
    row.names = NULL
  )
  df$data <- lapply(field(5), function(h) {
    if (h == "ERR") NULL else if (md5) h else hex_raw(h)
  })
  df[order(df$name, method = "radix"), , drop = FALSE]
}

# What zuarchive reads in the same file, in olefile_read()'s shape: the
# listing, and each stream read, NULL where it raised
# zuarchive_error_malformed.
zuarchive_cfb_read <- function(x) {
  z <- archive_open(x, format = "cfb")
  l <- archive_list(z)
  data <- lapply(seq_len(nrow(l)), function(i) {
    if (l$type[i] != "file") {
      return(raw(0))
    }
    tryCatch(
      archive_read(z, l$name[i]),
      zuarchive_error_malformed = function(e) NULL
    )
  })
  df <- data.frame(
    name = l$name,
    type = l$type,
    size = l$size,
    mtime = as.numeric(l$mtime),
    stringsAsFactors = FALSE
  )
  df$data <- data
  df[order(df$name, method = "radix"), , drop = FALSE]
}

# The paths of the streams (not the storages) a handle lists.
cfb_streams <- function(z) {
  l <- archive_list(z)
  l$name[l$type == "file"]
}

# The MD5 of a raw vector, through a file (tools::md5sum() takes bytes
# only from R 4.5).
md5_raw <- function(bytes) {
  path <- withr::local_tempfile()
  writeBin(bytes, path)
  unname(tools::md5sum(path))
}

# ---- test-hostile.R --------------------------------------------------

# For each hostile Compound File: what archive_list() does ("ok" or the
# subclass), and for those that list, what reading `member` does, with
# `intact`, another stream that still reads.
hostile_cfb_cases <- list(
  "cfb-fat-loop.cfb" = list(list = "ok", member = "big", read = "malformed",
                            intact = "a"),
  "cfb-fat-past-eof.cfb" = list(list = "ok", member = "big",
                                read = "malformed", intact = "a"),
  "cfb-dir-loop.cfb" = list(list = "malformed"),
  "cfb-truncated.cfb" = list(list = "ok", member = "big", read = "malformed",
                             intact = "a"),
  "cfb-minifat-cycle.cfb" = list(list = "ok", member = "a",
                                 read = "malformed", intact = "b"),
  "cfb-minifat-past.cfb" = list(list = "ok", member = "a",
                                read = "malformed", intact = "b"),
  "cfb-mini-short.cfb" = list(list = "ok", member = "b", read = "malformed",
                              intact = "a"),
  "cfb-size-chain.cfb" = list(list = "ok", member = "big",
                              read = "malformed", intact = "a"),
  "cfb-size-file.cfb" = list(list = "malformed"),
  "cfb-tree-loop.cfb" = list(list = "malformed"),
  "cfb-tree-range.cfb" = list(list = "malformed"),
  "cfb-tree-root.cfb" = list(list = "malformed"),
  "cfb-duplicate.cfb" = list(list = "ok", member = "a", read = "malformed",
                             intact = "big"),
  "cfb-nul-name.cfb" = list(list = "path"),
  "cfb-slash-name.cfb" = list(list = "path"),
  "cfb-byte-order.cfb" = list(list = "malformed"),
  "cfb-version.cfb" = list(list = "malformed"),
  "cfb-root-type.cfb" = list(list = "malformed"),
  "cfb-fat-count.cfb" = list(list = "malformed"),
  "cfb-entry-twice.cfb" = list(list = "malformed"),
  "cfb-v4-size-high.cfb" = list(list = "malformed")
)

# ---- test-limits.R ---------------------------------------------------

# Runs the Compound File readers over `bytes` under `limits`, by both
# routes, as expect_limit() does for ZIP; extraction is ZIP only.
expect_cfb_limit <- function(
  bytes,
  limits,
  member,
  data,
  refused = NULL,
  limit = NULL,
  info = ""
) {
  path <- withr::local_tempfile(fileext = ".cfb")
  writeBin(bytes, path)
  for (route in c("raw", "path")) {
    z <- archive_open(
      if (route == "raw") bytes else path,
      format = "cfb",
      limits = limits
    )
    run <- list(
      list = function() archive_list(z),
      read = function() archive_read(z, member),
      stream = function() {
        got <- raw(0)
        archive_stream(
          z,
          member,
          function(chunk) got <<- c(got, chunk),
          chunk_size = 7
        )
        got
      }
    )
    for (reader in names(run)) {
      where <- paste(info, route, reader)
      if (reader %in% refused) {
        err <- expect_error(
          run[[reader]](),
          class = "zuarchive_error_limit",
          info = where
        )
        expect_identical(err$limit, limit, info = where)
      } else {
        got <- run[[reader]]()
        if (reader != "list") expect_identical(got, data, info = where)
      }
    }
  }
}
