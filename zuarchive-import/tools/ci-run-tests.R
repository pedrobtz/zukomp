# The R suite as CI runs it, against the installed package: run from the
# package root after `R CMD INSTALL .`, as `Rscript tools/ci-run-tests.R`.
# The coverage workflow runs it over the instrumented install
# (`native-run`), so the native coverage figures come from this run.
# A file, not `Rscript -e`, because a multi-line `-e` dies on Windows before
# it runs anything.
#
# The tests run in the package's namespace, as under R CMD check, so internal
# functions are visible to them.
#
# Shuffled (the definition of done's `devtools::test(shuffle = TRUE)`, on
# every run): the tests in each file run in a random order, so one that leans
# on another's leftovers fails here. The seed is printed;
# ZUARCHIVE_TEST_SEED replays an order. tests/testthat.R does the same under
# R CMD check.
#
# NOT_CRAN is set as devtools::test() and R-CMD-check.yaml set it: this is CI,
# not CRAN, so tests behind skip_on_cran() (the symbol and C-core checks of
# test-abi.R and test-ctest.R) run here.
if (!nzchar(Sys.getenv("NOT_CRAN"))) {
  Sys.setenv(NOT_CRAN = "true")
}
library(testthat)
library(zuarchive)
seed <- suppressWarnings(as.integer(Sys.getenv("ZUARCHIVE_TEST_SEED")))
if (is.na(seed)) {
  seed <- as.integer(Sys.time()) %% 100000L
}
cat("test order seed:", seed, "(ZUARCHIVE_TEST_SEED to replay)\n")
set.seed(seed)
test_dir(
  "tests/testthat",
  package = "zuarchive",
  load_package = "installed",
  reporter = "summary",
  stop_on_failure = TRUE,
  shuffle = TRUE
)
