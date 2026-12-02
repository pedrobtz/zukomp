# Builders and readers for Snappy's block and framing formats (#173), for
# test-snappy.R.

# A framed stream as a list of chunks, each a type and its body.
snappy_chunks <- function(z) {
  out <- list()
  i <- 1L
  while (i <= length(z)) {
    len <- as.integer(z[i + 1L]) + 256L * as.integer(z[i + 2L]) +
      65536L * as.integer(z[i + 3L])
    body <- if (len > 0L) z[i + 3L + seq_len(len)] else raw(0)
    out[[length(out) + 1L]] <- list(type = as.integer(z[i]), body = body)
    i <- i + 4L + len
  }
  out
}

snappy_chunk <- function(type, body) {
  n <- length(body)
  c(as.raw(type), as.raw(n %% 256L), as.raw((n %/% 256L) %% 256L),
    as.raw(n %/% 65536L), body)
}

snappy_unchunk <- function(chunks) {
  do.call(c, lapply(chunks, function(k) snappy_chunk(k$type, k$body)))
}

# The uncompressed-length varint a raw block opens with.
snappy_varint <- function(n) {
  out <- raw(0)
  repeat {
    b <- n %% 128
    n <- n %/% 128
    if (n == 0) return(c(out, as.raw(b)))
    out <- c(out, as.raw(b + 128))
  }
}

snappy_literal <- function(x) {
  n <- length(x) - 1L
  if (n < 60L) return(c(as.raw(n * 4L), x))
  bytes <- raw(0)
  while (n > 0L) {
    bytes <- c(bytes, as.raw(n %% 256L))
    n <- n %/% 256L
  }
  c(as.raw((59L + length(bytes)) * 4L), bytes, x)
}

# The framing format's stream identifier chunk.
snappy_stream_id <- function() {
  as.raw(c(0xff, 0x06, 0x00, 0x00, 0x73, 0x4e, 0x61, 0x50, 0x70, 0x59))
}
