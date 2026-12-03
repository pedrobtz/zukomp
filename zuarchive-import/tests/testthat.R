# Shuffled, as tools/ci-run-tests.R runs the suite: the tests in each file
# run in a random order, so one that leans on another's leftovers fails
# under R CMD check too. The seed is printed; ZUARCHIVE_TEST_SEED replays an
# order.
#
# testthat and withr are in Suggests: without them (CRAN's NOSUGGESTS
# flavor, R-CMD-check.yaml's nosuggests job) the tests are skipped rather
# than failing on library(testthat).
if (requireNamespace("testthat", quietly = TRUE) &&
    requireNamespace("withr", quietly = TRUE)) {
  library(testthat)
  library(zuarchive)

  seed <- suppressWarnings(as.integer(Sys.getenv("ZUARCHIVE_TEST_SEED")))
  if (is.na(seed)) {
    seed <- as.integer(Sys.time()) %% 100000L
  }
  cat("test order seed:", seed, "(ZUARCHIVE_TEST_SEED to replay)\n")
  set.seed(seed)
  test_check("zuarchive", shuffle = TRUE)
}
