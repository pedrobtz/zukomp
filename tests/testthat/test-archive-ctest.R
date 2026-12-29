# The R-free core's own C tests (ctest/), run from the source tree, so the
# suite fails when they do. ctest/ is not in the built package, so this runs
# under devtools::test() and tools/ci-run-tests.R (the coverage job), not
# under R CMD check.

test_that("the core's C tests and the C interface's build without R and pass", {
  skip_on_cran()
  skip_on_os("windows")
  make <- Sys.which("make")
  skip_if(!nzchar(make), "make is not available")
  root <- source_root()
  skip_if(
    !nzchar(root) || !dir.exists(file.path(root, "ctest")),
    "no ctest/ in a source tree"
  )
  zukomp <- system.file(package = "zukomp")
  skip_if(!nzchar(zukomp), "zukomp is not installed")
  bin <- withr::local_tempfile()
  api_bin <- withr::local_tempfile()
  out <- suppressWarnings(system2(
    make,
    c(
      "-s",
      "-C",
      shQuote(file.path(root, "ctest")),
      paste0("BIN=", shQuote(bin)),
      paste0("API_BIN=", shQuote(api_bin)),
      paste0("ZUKOMP=", shQuote(zukomp))
    ),
    stdout = TRUE,
    stderr = TRUE,
    env = paste0("TMPDIR=", shQuote(tempdir()))
  ))
  expect_null(attr(out, "status"), info = paste(out, collapse = "\n"))
  # Both binaries ran: the core's tests and the C interface's
  # (ctest/test_capi.c, roadmap Stage 7).
  expect_true(
    any(grepl("^zuar_ctest: [0-9]+ checks, 0 failed", out)),
    info = paste(out, collapse = "\n")
  )
  expect_true(
    any(grepl("^zuar_capi_test: [0-9]+ checks, 0 failed", out)),
    info = paste(out, collapse = "\n")
  )
})
