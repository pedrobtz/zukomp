# The archive layer's workload of .github/workflows/alloc-failure.yaml (its
# alloc-failure-archive job; from zuarchive, #208), which runs it once per
# allocation with that allocation failed: every reader over both routes, a
# path and bytes in memory, a stored member and a deflated one.
#
#   R_ENABLE_JIT=0 Rscript tools/alloc/zuar-exercise.R             # workload
#   R_ENABLE_JIT=0 Rscript tools/alloc/zuar-exercise.R --baseline  # floor
#
# Run from the source tree's root. With --baseline it stops after the
# setup, just before the first archive_*() call, so the sweep's range is
# the archive layer's own work. An injected failure must end the run with an
# error (R's "cannot allocate", or the archive layer's "zuarchive: out of
# memory", ZUAR_E_NOMEM in R/archive-conditions.R); a result that
# comes back wrong stops it with "wrong result", which the sweep reports as
# a failure that did not say why. The JIT is off so the byte compiler's own
# allocations do not take positions in the sweep.

baseline <- "--baseline" %in% commandArgs(trailingOnly = TRUE)
suppressMessages(library(zukomp))

stored <- system.file("extdata", "hello.zip", package = "zukomp")
deflated <- file.path("tests", "testthat", "fixtures-archive", "go", "test.zip")
if (!file.exists(deflated)) {
  stop("run from the source tree's root")
}
bytes <- readBin(deflated, "raw", file.info(deflated)$size)
# test.txt is deflated in test.zip; its content, from Go's reader_test.go.
text <- charToRaw("This is a test text file.\n")
received <- raw(0)
collect <- function(chunk) received <<- c(received, chunk)
check <- function(ok) if (!isTRUE(ok)) stop("wrong result", call. = FALSE)

if (baseline) {
  quit(save = "no")
}

z <- archive_open(stored)
check(identical(archive_list(z)$name, "hello.txt"))
check(identical(archive_read(z, "hello.txt", as = "text"), "hello"))

z <- archive_open(bytes)
check(identical(archive_list(z)$name, c("test.txt", "gophercolor16x16.png")))
check(identical(archive_read(z, "test.txt"), text))
archive_stream(z, "test.txt", collect, chunk_size = 5)
check(identical(received, text))

z <- archive_open(deflated)
check(identical(archive_read(z, "test.txt"), text))
