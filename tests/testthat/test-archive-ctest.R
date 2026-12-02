# The R-free core's own C tests (ctest/), run from the source tree, so the
# suite fails when they do. ctest/ is not in the built package, so this runs
# under devtools::test() and tools/ci-run-tests.R (the coverage job), not
# under R CMD check.

test_that("the core's C tests build without R and pass", {
  skip_on_cran()
  skip_on_os("windows")
  make <- Sys.which("make")
  skip_if(!nzchar(make), "make is not available")
  root <- source_root()
  skip_if(!nzchar(root) || !dir.exists(file.path(root, "ctest")), "no ctest/ in a source tree")
  bin <- withr::local_tempfile()
  out <- suppressWarnings(system2(make,
    c("-s", "-C", shQuote(file.path(root, "ctest")), paste0("BIN=", shQuote(bin))),
    stdout = TRUE, stderr = TRUE,
    env = paste0("TMPDIR=", shQuote(tempdir()))
  ))
  expect_null(attr(out, "status"), info = paste(out, collapse = "\n"))
  expect_true(any(grepl("checks, 0 failed", out)), info = paste(out, collapse = "\n"))
})
