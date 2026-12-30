# Helpers of the ZIP reader's tests (test-zip-read.R, test-hostile.R,
# test-limits.R, test-handle.R), here rather than at file scope so the
# suite runs shuffled.

# ---- test-zip-read.R -------------------------------------------------

open_zip <- function(x) archive_open(x, format = "zip")

# Every member's bytes, by archive_read(), in list order.
read_all <- function(z, names = archive_list(z)$name) {
  lapply(names, function(n) archive_read(z, n))
}

# A member's bytes through archive_stream(), and the chunk lengths seen.
stream_all <- function(z, name, chunk_size) {
  got <- list()
  n <- archive_stream(
    z,
    name,
    function(chunk) got[[length(got) + 1L]] <<- chunk,
    chunk_size = chunk_size
  )
  list(
    bytes = if (length(got)) do.call(c, got) else raw(0),
    lengths = lengths(got),
    n = n
  )
}

# ---- test-hostile.R --------------------------------------------------

hostile <- function(name) test_path("fixtures-archive", "hostile", name)

# For each fixture: what archive_list() does ("ok" or the subclass), and
# for those that list, what reading the member does.
hostile_cases <- list(
  "bomb-ratio.zip" = list(
    list = "ok",
    member = "zeros",
    read = "limit",
    limit = "max_ratio"
  ),
  "bomb-size.zip" = list(list = "ok", member = "zeros", read = "malformed"),
  "overlap.zip" = list(list = "malformed"),
  "entries.zip" = list(list = "malformed"),
  "truncated-cd.zip" = list(list = "malformed"),
  "out-of-bounds.zip" = list(list = "malformed"),
  "bad-crc.zip" = list(list = "ok", member = "a.txt", read = "crc"),
  "zipcrypto.zip" = list(
    list = "ok",
    member = "secret.txt",
    read = "encrypted"
  ),
  "aes.zip" = list(list = "ok", member = "secret.txt", read = "encrypted"),
  "zstd.zip" = list(list = "ok", member = "data.bin", read = "malformed"),
  "duplicate.zip" = list(list = "ok", member = "a.txt", read = "malformed"),
  "nul-name.zip" = list(list = "path"),
  "truncated-deflate.zip" = list(
    list = "ok",
    member = "cut.txt",
    read = "malformed"
  ),
  "bad-local.zip" = list(list = "ok", member = "a.txt", read = "malformed")
)

# ---- test-limits.R ---------------------------------------------------

# Runs every reader over `bytes` under `limits`, by both routes. `refused`
# NULL expects each to succeed (reading `member` as `data`); otherwise the
# readers in `refused` must raise zuarchive_error_limit naming that limit,
# and the others succeed.
expect_limit <- function(
  bytes,
  limits,
  member,
  data,
  refused = NULL,
  limit = NULL,
  info = ""
) {
  path <- withr::local_tempfile(fileext = ".zip")
  writeBin(bytes, path)
  for (route in c("raw", "path")) {
    z <- archive_open(
      if (route == "raw") bytes else path,
      format = "zip",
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
      },
      # archive_extract() (Stage 3) reaches every limit through the same
      # reader; a refusal writes nothing.
      extract = function() {
        exdir <- withr::local_tempdir()
        done <- FALSE
        withr::defer(
          if (!done) expect_identical(tree(exdir), character(0), info = where)
        )
        written <- archive_extract(z, exdir, members = member)
        done <- TRUE
        read_bytes(written[[1]])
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

all_readers <- c("list", "read", "stream", "extract")

member_readers <- c("read", "stream", "extract")

codecs <- c("stored", "deflate")

# ---- test-handle.R ---------------------------------------------------

stream_member <- function() {
  data <- as.raw(rep(0:255, 40))
  list(
    data = data,
    bytes = zip_build(list(
      zip_member("m.bin", data, "deflate"),
      zip_member("s.txt", charToRaw("small"))
    ))
  )
}
