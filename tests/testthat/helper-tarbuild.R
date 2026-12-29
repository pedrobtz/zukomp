# A tar writer for tests that need one exact layout: every header field set
# by hand, from POSIX.1-2017's "ustar Interchange Format" and "pax
# Interchange Format" and the GNU tar manual's "Basic Tar Format" (struct
# posix_header, OLDGNU_MAGIC, the 'L' long name record). The hostile
# fixtures (tools/zuar/fixtures/make-fixtures.R) and the limit and truncation
# tests are built with it; test-tarbuild.R checks it against utils::untar(),
# GNU tar and bsdtar.

# n as an octal field of `width` bytes: width - 1 digits and a NUL.
tar_octal <- function(n, width) {
  c(charToRaw(zero_pad(tar_octal_digits(n), width - 1L)), as.raw(0))
}

zero_pad <- function(s, width) {
  paste0(strrep("0", max(0L, width - nchar(s))), s)
}

tar_octal_digits <- function(n) {
  if (n == 0) {
    return("0")
  }
  out <- character(0)
  while (n > 0) {
    out <- c(as.character(n %% 8), out)
    n <- n %/% 8
  }
  paste(out, collapse = "")
}

# s (a string or raw vector) in a field of `width` bytes, NUL-padded.
tar_field <- function(s, width) {
  b <- if (is.raw(s)) s else charToRaw(enc2utf8(s))
  if (length(b) > width) {
    stop("tar_field(): ", length(b), " bytes do not fit in ", width)
  }
  c(b, raw(width - length(b)))
}

# Sets the checksum field (offset 148, 8 bytes) of a 512-byte header to the
# sum of its bytes with the field counted as spaces: six octal digits, NUL,
# space.
tar_checksum <- function(h) {
  h[149:156] <- charToRaw("        ")
  sum <- sum(as.integer(h))
  h[149:156] <- c(
    charToRaw(zero_pad(tar_octal_digits(sum), 6L)),
    as.raw(0),
    charToRaw(" ")
  )
  h
}

# One 512-byte header. `format`: "ustar" (magic "ustar\0", version "00"),
# "gnu" (OLDGNU_MAGIC "ustar  \0") or "v7" (no magic). `size` and `mtime`
# are numbers written in octal, or raw vectors written into the field as
# they are (base-256, non-octal text). `set` is a named list of 0-based
# offsets and raw bytes put over the header before its checksum.
tar_header <- function(
  name,
  size = 0,
  type = "0",
  mtime = 0,
  link = "",
  format = "ustar",
  mode = 420,
  prefix = "",
  set = list(),
  checksum = TRUE
) {
  num <- function(x, width) if (is.raw(x)) tar_field(x, width) else tar_octal(x, width)
  h <- c(
    tar_field(name, 100),
    tar_octal(mode, 8),
    tar_octal(0, 8),
    tar_octal(0, 8),
    num(size, 12),
    num(mtime, 12),
    raw(8),
    if (is.raw(type)) type else charToRaw(type),
    tar_field(link, 100)
  )
  tail <- switch(
    format,
    ustar = c(
      charToRaw("ustar"), as.raw(0), charToRaw("00"),
      raw(32), raw(32), tar_octal(0, 8), tar_octal(0, 8),
      tar_field(prefix, 155), raw(12)
    ),
    gnu = c(charToRaw("ustar  "), as.raw(0), raw(247)),
    v7 = raw(255),
    stop("unknown format ", format)
  )
  h <- c(h, tail)
  stopifnot(length(h) == 512L)
  for (at in names(set)) {
    b <- set[[at]]
    k <- as.integer(at)
    h[(k + 1L):(k + length(b))] <- b
  }
  if (checksum) tar_checksum(h) else h
}

# data padded with zeros to a whole number of 512-byte blocks.
tar_pad <- function(data) {
  c(data, raw((512L - length(data) %% 512L) %% 512L))
}

# A member: its header and its data, padded. `size` defaults to the data's.
tar_entry <- function(name, data = raw(0), type = "0", size = length(data), ...) {
  if (is.character(data)) {
    data <- charToRaw(data)
  }
  c(tar_header(name, size = size, type = type, ...), tar_pad(data))
}

# One pax record, "<len> <key>=<value>\n", <len> counting the whole record.
tar_pax_record <- function(key, value) {
  body <- c(charToRaw(" "), charToRaw(key), charToRaw("="),
    if (is.raw(value)) value else charToRaw(enc2utf8(value)), charToRaw("\n"))
  n <- length(body) + 1L
  while (nchar(as.character(n)) + length(body) != n) {
    n <- nchar(as.character(n)) + length(body)
  }
  c(charToRaw(as.character(n)), body)
}

# A pax extended header ('x', or 'g' for a global one) holding `records`, a
# named list (or the raw bytes of the records, to write them wrong).
tar_pax <- function(records, type = "x", name = "PaxHeader", ...) {
  data <- if (is.raw(records)) {
    records
  } else {
    do.call(c, unname(Map(tar_pax_record, names(records), records)))
  }
  tar_entry(name, data, type = type, ...)
}

# A GNU long name ('L') or long link ('K') record for `value`, with its
# terminating NUL, as GNU tar writes it.
tar_gnu_long <- function(value, type = "L") {
  data <- c(charToRaw(enc2utf8(value)), as.raw(0))
  tar_entry("././@LongLink", data, type = type, format = "gnu")
}

# The end of an archive: two zero blocks.
tar_end <- function() raw(1024)

# The pieces, then the end.
tar_build <- function(...) {
  c(..., tar_end())
}
