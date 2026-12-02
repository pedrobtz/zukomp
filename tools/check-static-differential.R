# Requirement 8 of #173: for every codec, zukomp_static_api() (libzukomp.a,
# through tools/zukomplink) and zukomp_api() (the shared object's registered
# table, through tools/zukomptest) give identical bytes -- encoding the same
# payloads at the default, fastest and best levels, and decoding zukomp's
# whole fixture corpus, reference-encoded streams and each other's output.
#
# Run by tools/check-linking.sh, with zukomp, zukomptest and zukomplink
# installed in R_LIBS, from the package root. Exits non-zero on the first
# difference, naming it.
suppressPackageStartupMessages({
  library(zukomplink)
  library(zukomptest)
})

fail <- function(...) {
  cat("FAIL:", ..., "\n", file = stderr())
  quit(status = 1L)
}

same <- function(a, b, what) {
  if (!identical(a$status, b$status) || !identical(a$bytes, b$bytes)) {
    fail(what, ": static table says", a$status, "with", length(a$bytes),
         "bytes; zukomp_api() says", b$status, "with", length(b$bytes))
  }
}

codecs <- static_table()$codecs
# zukomp's own codecs: zukomptest registers stand-ins of its own (brotli,
# xor5a and the stall codecs) into the shared object's registry, which the
# static table, complete and immutable, never has.
from_shlib <- zukomp::komp_codecs()
from_shlib <- from_shlib$id[from_shlib$available & from_shlib$source == "zukomp"]
if (!setequal(codecs, from_shlib)) {
  fail("the tables list different codecs: static", paste(codecs, collapse = ","),
       "vs zukomp_api()", paste(from_shlib, collapse = ","))
}

lcg <- function(n) {
  x <- 1
  out <- raw(n)
  for (i in seq_len(n)) {
    x <- (75 * x + 74) %% 65537
    out[i] <- as.raw(x %% 256)
  }
  out
}
payloads <- list(
  empty = raw(0),
  one = as.raw(0x5a),
  bytes = as.raw(0:255),
  text = charToRaw(strrep("zukomp's codecs, by either route\n", 4000)),
  lcg = lcg(70000)
)

compared <- 0L
for (codec in codecs) {
  lv <- codec_levels_via_c(codec)
  levels <- unique(list(NULL, unname(lv[["fast"]]), unname(lv[["best"]])))
  for (name in names(payloads)) {
    p <- payloads[[name]]
    for (level in levels) {
      what <- paste(codec, name, "level", if (is.null(level)) "default" else level)
      a <- static_compress(p, codec, level)
      b <- compress_one_via_c(p, codec, level)
      same(a, b, paste("encode", what))
      if (a$status != "ZU_OK") fail("encode", what, "gave", a$status)
      # And each route decodes the other's stream to the payload.
      da <- static_decompress(b$bytes, codec, cap = length(p),
                              max_output = length(p), expected_size = length(p))
      db <- decompress_one_via_c(a$bytes, codec, cap = length(p),
                                 max_output = length(p),
                                 expected_size = length(p))
      same(da, db, paste("decode", what))
      if (!identical(da$bytes, p)) fail("decode", what, "lost the payload")
      compared <- compared + 1L
    }
  }
}

dir <- "tests/testthat/fixtures"
m <- utils::read.delim(file.path(dir, "MANIFEST.tsv"), colClasses = "character")
for (i in seq_len(nrow(m))) {
  path <- file.path(dir, m$codec[i], m$file[i])
  bytes <- readBin(path, "raw", file.size(path))
  n <- as.numeric(m$n[i]) * as.numeric(m$members[i])
  for (expected in list(n, NULL)) {
    a <- static_decompress(bytes, m$codec[i], cap = n + 16, max_output = n + 16,
                           expected_size = expected)
    b <- decompress_one_via_c(bytes, m$codec[i], cap = n + 16,
                              max_output = n + 16, expected_size = expected)
    same(a, b, paste("decode fixture", path))
    compared <- compared + 1L
  }
}
# The malformed corpus too: the two routes must fail alike, not only
# succeed alike.
for (sub in c("malformed", "snappy-google")) {
  files <- setdiff(list.files(file.path(dir, sub)), c("MANIFEST.tsv", "README.md"))
  for (f in files) {
    bytes <- readBin(file.path(dir, sub, f), "raw", file.size(file.path(dir, sub, f)))
    for (codec in codecs) {
      a <- static_decompress(bytes, codec, cap = 1e5, max_output = 1e5)
      b <- decompress_one_via_c(bytes, codec, cap = 1e5, max_output = 1e5)
      same(a, b, paste("decode", sub, f, "as", codec))
      compared <- compared + 1L
    }
  }
}
cat("==> static table and zukomp_api() agree on", compared, "comparisons over",
    length(codecs), "codecs\n")
