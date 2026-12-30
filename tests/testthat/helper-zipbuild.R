# A ZIP writer in plain R, byte by byte from APPNOTE.TXT 6.3.10, for the
# tests' own archives: every field can be set, so a test can put a member at
# exactly a limit or break exactly one rule. tools/zuar/fixtures/make-fixtures.R
# sources this file for the hostile fixtures. test-zipbuild.R checks it
# against zip::zip_list() and zip::unzip(), so a wrong builder cannot turn
# a failing read into a passing one.

le16 <- function(x) {
  x <- as.double(x)
  as.raw(c(x %% 256, (x %/% 256) %% 256))
}
le32 <- function(x) {
  x <- as.double(x)
  c(le16(x %% 65536), le16((x %/% 65536) %% 65536))
}

# CRC-32 (ISO 3309, the ZIP polynomial 0xEDB88320, reflected), computed on
# two 16-bit halves: R's integers cannot hold 32 unsigned bits, and the one
# bit pattern 0x80000000 is NA_integer_.
crc32_table <- local({
  hi <- integer(256)
  lo <- integer(256)
  for (n in 0:255) {
    h <- 0L
    l <- n
    for (k in 1:8) {
      odd <- bitwAnd(l, 1L) == 1L
      l <- bitwOr(bitwShiftR(l, 1L), bitwShiftL(bitwAnd(h, 1L), 15L))
      h <- bitwShiftR(h, 1L)
      if (odd) {
        h <- bitwXor(h, 0xEDB8L)
        l <- bitwXor(l, 0x8320L)
      }
    }
    hi[n + 1L] <- h
    lo[n + 1L] <- l
  }
  list(hi = hi, lo = lo)
})

crc32_bytes <- function(x) {
  h <- 0xFFFFL
  l <- 0xFFFFL
  for (b in as.integer(x)) {
    i <- bitwAnd(bitwXor(l, b), 0xFFL) + 1L
    l <- bitwOr(bitwShiftR(l, 8L), bitwShiftL(bitwAnd(h, 0xFFL), 8L))
    h <- bitwShiftR(h, 8L)
    h <- bitwXor(h, crc32_table$hi[i])
    l <- bitwXor(l, crc32_table$lo[i])
  }
  bitwXor(h, 0xFFFFL) * 65536 + bitwXor(l, 0xFFFFL)
}

# Raw DEFLATE (RFC 1951) of x. Not R's memCompress(): its libdeflate
# compressor is a block valgrind reports as possibly lost (the valgrind
# job, 2026-12-02), memory the tests would then own. The stream is taken
# from a ZIP zuarchive's own writer makes (miniz, level 6): the payload
# after the local header (APPNOTE.TXT 4.3.7). The writer stores a member
# of three bytes or fewer; such data, and any the writer stored, becomes
# one final stored block (RFC 1951 3.2.4), a valid DEFLATE stream too.
deflate_raw <- function(x) {
  dir <- tempfile("zuarchive-deflate-")
  dir.create(dir)
  on.exit(unlink(dir, recursive = TRUE))
  src <- file.path(dir, "x")
  writeBin(x, src)
  out <- file.path(dir, "x.zip")
  archive_write(out, src, names = "x", compression = "deflate")
  z <- readBin(out, "raw", file.size(out))
  u16 <- function(at) as.integer(z[at + 1L]) + 256L * as.integer(z[at + 2L])
  method <- u16(8)
  csize <- sum(as.double(z[18 + 1:4]) * 256^(0:3))
  start <- 30 + u16(26) + u16(28)
  payload <- z[start + seq_len(csize)]
  if (method == 8L) {
    return(payload)
  }
  n <- length(x)
  stopifnot(n <= 65535)
  c(as.raw(1), as.raw(n %% 256), as.raw(n %/% 256),
    as.raw(255 - n %% 256), as.raw(255 - n %/% 256), x)
}

# The MS-DOS date and time fields (APPNOTE.TXT 4.4.6) of 2026-12-02 00:00.
dos_date_default <- (2026 - 1980) * 512 + 12 * 32 + 2

# One member. `data` is the uncompressed bytes, `codec` how they are
# compressed; everything else defaults to what a correct writer would put
# there, and any field can be overridden:
# `payload` (the bytes after the local header), `crc`, `size`,
# `compressed`, `method` (a number), `flags`, `extra` (central directory),
# `local_extra`, `local_name`, `made_by`, `external`, `dos_time`,
# `dos_date`, `offset` (the local header offset the central directory
# records), `local_method`, `local_crc`.
zip_member <- function(
  name,
  data = raw(0),
  codec = c("stored", "deflate"),
  ...
) {
  codec <- match.arg(codec)
  name_raw <- if (is.raw(name)) name else charToRaw(enc2utf8(name))
  payload <- if (codec == "deflate") deflate_raw(data) else data
  m <- list(
    name = name_raw,
    data = data,
    payload = payload,
    method = if (codec == "deflate") 8 else 0,
    crc = crc32_bytes(data),
    size = length(data),
    compressed = length(payload),
    flags = 0,
    extra = raw(0),
    local_extra = raw(0),
    made_by = 20,
    external = 0,
    dos_time = 0,
    dos_date = dos_date_default
  )
  over <- list(...)
  m[names(over)] <- over
  if (!"compressed" %in% names(over)) {
    m$compressed <- length(m$payload)
  }
  if (is.null(m$local_name)) {
    m$local_name <- m$name
  }
  if (is.null(m$local_method)) {
    m$local_method <- m$method
  }
  if (is.null(m$local_crc)) {
    m$local_crc <- m$crc
  }
  m
}

# The archive: each member's local header and payload, the central
# directory, and the end of central directory record. `entries`,
# `cd_size`, `cd_offset` and `comment` override the record's fields;
# `trailer` is appended after it.
zip_build <- function(
  members,
  entries = length(members),
  cd_size = NULL,
  cd_offset = NULL,
  comment = raw(0),
  trailer = raw(0)
) {
  body <- raw(0)
  offsets <- numeric(length(members))
  for (i in seq_along(members)) {
    m <- members[[i]]
    offsets[i] <- length(body)
    body <- c(
      body,
      le32(0x04034b50),
      le16(20),
      le16(m$flags),
      le16(m$local_method),
      le16(m$dos_time),
      le16(m$dos_date),
      le32(m$local_crc),
      le32(m$compressed),
      le32(m$size),
      le16(length(m$local_name)),
      le16(length(m$local_extra)),
      m$local_name,
      m$local_extra,
      m$payload
    )
  }
  cd <- raw(0)
  for (i in seq_along(members)) {
    m <- members[[i]]
    cd <- c(
      cd,
      le32(0x02014b50),
      le16(m$made_by),
      le16(20),
      le16(m$flags),
      le16(m$method),
      le16(m$dos_time),
      le16(m$dos_date),
      le32(m$crc),
      le32(m$compressed),
      le32(m$size),
      le16(length(m$name)),
      le16(length(m$extra)),
      le16(0),
      le16(0),
      le16(0),
      le32(m$external),
      le32(if (is.null(m$offset)) offsets[i] else m$offset),
      m$name,
      m$extra
    )
  }
  c(
    body,
    cd,
    le32(0x06054b50),
    le16(0),
    le16(0),
    le16(entries),
    le16(entries),
    le32(if (is.null(cd_size)) length(cd) else cd_size),
    le32(if (is.null(cd_offset)) length(body) else cd_offset),
    le16(length(comment)),
    comment,
    trailer
  )
}

# The byte offset (1-based, into the result of zip_build()) of member i's
# payload, for a test that flips one of its bytes.
zip_payload_at <- function(members, i) {
  at <- 0
  for (k in seq_len(i)) {
    m <- members[[k]]
    start <- at + 30 + length(m$local_name) + length(m$local_extra)
    at <- start + length(m$payload)
  }
  start + 1
}
