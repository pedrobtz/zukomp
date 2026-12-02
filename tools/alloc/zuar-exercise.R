# The workload of .github/workflows/alloc-failure.yaml, which runs it once
# per allocation with that allocation failed: every reader over both
# routes, a path and bytes in memory, a stored member and a deflated one.
#
#   R_ENABLE_JIT=0 Rscript tools/alloc-exercise.R             # the workload
#   R_ENABLE_JIT=0 Rscript tools/alloc-exercise.R --baseline  # its floor
#
# Run from the source tree's root. With --baseline it stops after the
# setup, just before the first zuarchive call, so the sweep's range is
# zuarchive's own work. An injected failure must end the run with an error
# (R's "cannot allocate", or zuarchive's "out of memory"); a result that
# comes back wrong stops it with "wrong result", which the sweep reports as
# a failure that did not say why. The JIT is off so the byte compiler's own
# allocations do not take positions in the sweep.

baseline <- "--baseline" %in% commandArgs(trailingOnly = TRUE)
suppressMessages(library(zuarchive))

stored <- system.file("extdata", "hello.zip", package = "zuarchive")
deflated <- file.path("tests", "testthat", "fixtures", "go", "test.zip")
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
