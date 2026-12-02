# Helpers for test-writer.R: an independent CRC-32, the DOS date and time
# fields a time should give, and a reader of those fields straight out of
# the bytes. None of them goes through miniz, which is the point: each is a
# second opinion on what the writer produced.

# CRC-32 (ISO-HDLC, the one ZIP uses), bit by bit, as two 16-bit halves
# because R's bitw*() work on 32-bit signed integers. Slow, and fine at
# these sizes.
crc32_r <- function(x) {
  hi <- 0xFFFFL
  lo <- 0xFFFFL
  for (b in as.integer(x)) {
    lo <- bitwXor(lo, b)
    for (k in 1:8) {
      lsb <- bitwAnd(lo, 1L)
      lo <- bitwOr(bitwShiftR(lo, 1L), bitwShiftL(bitwAnd(hi, 1L), 15L))
      hi <- bitwShiftR(hi, 1L)
      if (lsb == 1L) {
        hi <- bitwXor(hi, 0xEDB8L)
        lo <- bitwXor(lo, 0x8320L)
      }
    }
  }
  bitwXor(hi, 0xFFFFL) * 65536 + bitwXor(lo, 0xFFFFL)
}

# The range the DOS fields hold, as seconds since the epoch in UTC:
# 1980-01-01 00:00:00 and 2107-12-31 23:59:58.
dos_lo <- function() as.numeric(as.POSIXct("1980-01-01 00:00:00", tz = "UTC"))
dos_hi <- function() as.numeric(as.POSIXct("2107-12-31 23:59:58", tz = "UTC"))

# What the writer must store for a time, by R's own UTC conversion: clamped
# to the range, seconds halved. NA means no time given, which stores zeros.
dos_fields <- function(t) {
  if (is.na(t)) {
    return(c(time = 0L, date = 0L))
  }
  t <- min(max(t, dos_lo()), dos_hi())
  lt <- as.POSIXlt(t, origin = "1970-01-01", tz = "UTC")
  c(time = lt$hour * 2048L + lt$min * 32L + as.integer(lt$sec) %/% 2L,
    date = (lt$year + 1900L - 1980L) * 512L + (lt$mon + 1L) * 32L + lt$mday)
}

le16 <- function(x, at) {
  as.integer(x[at + 1L]) + 256L * as.integer(x[at + 2L])
}
le32 <- function(x, at) {
  le16(x, at) + 65536 * le16(x, at + 2L)
}

# The time and date fields of every member, from both the central directory
# and the member's local header, read from the bytes by offset (APPNOTE.TXT
# 4.3.7, 4.3.12, 4.3.16). Assumes what miniz writes: one disk, no ZIP64.
dos_fields_in <- function(zip) {
  eocd <- NA_integer_
  for (at in rev(seq_len(length(zip) - 21L) - 1L)) {
    if (le32(zip, at) == 0x06054b50) {
      eocd <- at
      break
    }
  }
  stopifnot(!is.na(eocd))
  n <- le16(zip, eocd + 10L)
  at <- le32(zip, eocd + 16L)
  out <- data.frame(name = character(n), cd_time = integer(n),
                    cd_date = integer(n), lh_time = integer(n),
                    lh_date = integer(n))
  for (i in seq_len(n)) {
    stopifnot(le32(zip, at) == 0x02014b50)
    name_len <- le16(zip, at + 28L)
    lh <- le32(zip, at + 42L)
    stopifnot(le32(zip, lh) == 0x04034b50)
    out$name[i] <- rawToChar(zip[at + 46L + seq_len(name_len)])
    out$cd_time[i] <- le16(zip, at + 12L)
    out$cd_date[i] <- le16(zip, at + 14L)
    out$lh_time[i] <- le16(zip, lh + 10L)
    out$lh_date[i] <- le16(zip, lh + 12L)
    at <- at + 46L + name_len + le16(zip, at + 30L) + le16(zip, at + 32L)
  }
  out
}

# The members test-writer.R writes, with one time each; the last has none.
writer_names <- function() {
  c("hello.txt", "text.txt", "lcg.bin", "dir/nested.txt", "empty.txt")
}
writer_data <- function() {
  list(charToRaw("zukomp writes ZIP containers\n"), payload_text(),
       payload_lcg(3000L), charToRaw("a member in a directory\n"), raw(0))
}
writer_mtime <- function() {
  # 2026-09-21 12:34:56 UTC, an odd second, then a day apart; then none.
  t <- as.numeric(as.POSIXct("2026-09-21 12:34:56", tz = "UTC"))
  c(t, t + 86400, t + 2 * 86400, t + 3 * 86400, NA)
}
