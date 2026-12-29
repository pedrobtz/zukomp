# This file is part of the standard setup for testthat.
# It is recommended that you do not modify it.
#
# Where should you do additional test configuration?
# Learn more about the roles of various files in:
# * https://r-pkgs.org/testing-design.html#sec-tests-files-overview
# * https://testthat.r-lib.org/articles/special-files.html
#
# One change, from zuarchive (#208): testthat and withr are in Suggests, so
# without them (CRAN's noSuggests flavour, R-CMD-check.yaml's nosuggests
# job) the tests are skipped rather than failing on library(testthat).

if (requireNamespace("testthat", quietly = TRUE) &&
    requireNamespace("withr", quietly = TRUE)) {
  library(testthat)
  library(zukomp)

  test_check("zukomp")
}
