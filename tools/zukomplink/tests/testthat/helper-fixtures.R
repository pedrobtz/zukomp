# zukomp's codec fixture corpus (tests/testthat/fixtures in zukomp's
# repository): streams written by the reference encoders -- Python's zlib,
# the zstd and lz4 command-line tools, python-snappy -- with the payload each
# decodes to named in MANIFEST.tsv and rebuilt by zukomp's own
# helper-corpus.R, which the generators use too. Both are read in place
# rather than copied, so each has one copy. This fixture is only ever run
# from zukomp's repository (by tools/check-linking.sh); ZUKOMP_FIXTURES
# overrides the path.
#
# Not found is a failure, not a skip: a skip here would let the static
# table's every-codec check pass having decoded nothing.
fixture_dir <- function() {
  dir <- Sys.getenv("ZUKOMP_FIXTURES")
  if (!nzchar(dir)) {
    dir <- testthat::test_path("..", "..", "..", "..", "tests", "testthat",
                               "fixtures")
  }
  if (!file.exists(file.path(dir, "MANIFEST.tsv"))) {
    stop("zukomp's fixture corpus is not at ", dir,
         "; set ZUKOMP_FIXTURES", call. = FALSE)
  }
  normalizePath(dir)
}

fixture_manifest <- function() {
  dir <- fixture_dir()
  m <- utils::read.delim(file.path(dir, "MANIFEST.tsv"),
                         colClasses = "character")
  m$path <- file.path(dir, m$codec, m$file)
  m$n <- as.numeric(m$n)
  m
}

read_bytes <- function(path) {
  readBin(path, "raw", file.size(path))
}

# The plaintext a manifest row decodes to: helper-corpus.R's payload,
# repeated once per member.
fixture_plaintext <- function(row) {
  env <- new.env()
  sys.source(file.path(dirname(fixture_dir()), "helper-corpus.R"), env)
  one <- env$new_payload(row$payload, row$n)
  members <- as.integer(row$members)
  if (members > 1L) rep(one, members) else one
}

# Every codec zukomp builds in, as zukomp_static_api() must list them.
all_codecs <- function() {
  c("identity", "deflate-raw", "zlib", "gzip", "zstd", "lz4-frame",
    "lz4-block", "snappy-frame", "snappy-raw")
}
