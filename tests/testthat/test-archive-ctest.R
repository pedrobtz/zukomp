# The archive layer's own C tests (ctest/zuar/), run from the source tree,
# so the suite fails when they do. ctest/ is not in the built package, so
# this runs under devtools::test() and tools/ci/run-tests.R, not under R CMD
# check.

test_that("the core's C tests and the C interface's build without R and pass", {
  skip_on_cran()
  skip_on_os("windows")
  make <- Sys.which("make")
  skip_if(!nzchar(make), "make is not available")
  root <- source_root()
  skip_if(
    !nzchar(root) || !dir.exists(file.path(root, "ctest", "zuar")),
    "no ctest/zuar/ in a source tree"
  )
  bin <- withr::local_tempfile()
  api_bin <- withr::local_tempfile()
  # miniz and the codecs: the libzukomp.a the in-tree build left, or, with
  # none, compiled by ctest/zuar/Makefile into a temporary directory.
  built <- file.path(root, "src", "libzukomp.a")
  zk <- if (file.exists(built)) {
    paste0("ZK_LIB=", shQuote(built))
  } else {
    paste0("ZK_BUILD=", shQuote(withr::local_tempdir()))
  }
  out <- suppressWarnings(system2(
    make,
    c(
      "-s",
      "-C",
      shQuote(file.path(root, "ctest", "zuar")),
      paste0("BIN=", shQuote(bin)),
      paste0("API_BIN=", shQuote(api_bin)),
      zk
    ),
    stdout = TRUE,
    stderr = TRUE,
    env = paste0("TMPDIR=", shQuote(tempdir()))
  ))
  expect_null(attr(out, "status"), info = paste(out, collapse = "\n"))
  # Both binaries ran: the core's tests and the C interface's
  # (ctest/zuar/test_capi.c, roadmap Stage 7).
  expect_true(
    any(grepl("^zuar_ctest: [0-9]+ checks, 0 failed", out)),
    info = paste(out, collapse = "\n")
  )
  expect_true(
    any(grepl("^zuar_capi_test: [0-9]+ checks, 0 failed", out)),
    info = paste(out, collapse = "\n")
  )
})
