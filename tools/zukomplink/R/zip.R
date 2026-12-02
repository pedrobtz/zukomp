# The R face of the archive consumer. Nothing here touches zukomp: see
# NAMESPACE for why that is the point rather than an omission.

# The C layer raises with Rf_error(), which produces a plain simpleError.
# zukomp's own testing convention is to assert on condition classes and never
# on message text, so that a rewording is not forty broken tests -- a fixture
# has no licence to be looser about that than the package it is testing, and
# these messages are the ones a zuxlsx developer will read when the archive
# wiring is wrong. Re-raising is the cheapest way to get a class onto them
# without teaching the C layer about condition objects.
zl_classed <- function(expr) {
  withCallingHandlers(
    expr,
    error = function(e) {
      stop(errorCondition(conditionMessage(e),
                          class = c("zukomplink_error", "zukomplink_condition"),
                          call = sys.call(-1)))
    }
  )
}

zip_members <- function(path) {
  zl_classed(.Call(C_zip_members, path.expand(path)))
}

# chunk = 0 reads each member in one call; any positive value is taken
# literally, down to one byte per call. A pull-style reader is only a
# streaming reader if its output does not depend on that number.
zip_extract <- function(path, name, chunk = 0L) {
  zl_classed(.Call(C_zip_extract, path.expand(path), name, as.integer(chunk)))
}

miniz_version <- function() {
  .Call(C_miniz_version)
}

# The writer (#174). `mtime` is seconds since the epoch, one per member; NA
# means no time given, which must not read the clock. `sink` picks the heap
# writer or the write-callback writer, `add` whether members are handed over
# whole or pulled through a read callback (which writes data descriptors).
zip_write <- function(names, data, mtime = NA_real_, level = 6L,
                      sink = c("heap", "callback"),
                      add = c("mem", "read_callback")) {
  sink <- match.arg(sink)
  add <- match.arg(add)
  mtime <- rep_len(as.double(mtime), length(names))
  zl_classed(.Call(C_zip_write, as.character(names), as.list(data), mtime,
                   as.integer(level), as.integer(sink == "callback"),
                   as.integer(add == "read_callback")))
}

# Every member of an archive held in memory: name, bytes, the CRC-32 and
# method the central directory records, and miniz's m_time.
zip_read_mem <- function(zip) {
  zl_classed(.Call(C_zip_read_mem, zip))
}
