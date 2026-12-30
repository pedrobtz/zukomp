# Helpers for the codec tests (roadmap Stage 6). fixtures/codecs/ holds each
# Stage 5 reference tar (fixtures/tar/) compressed by the system's gzip,
# zstd and lz4, under the file name plus these extensions (PROVENANCE).
codec_plain <- c(
  "utils.tar" = "utils.tar",
  "gnu.tar" = "gnu.tar",
  "gnu-pax.tar" = "gnu-pax.tar",
  "bsdtar.tar" = "bsdtar.tar"
)
codec_ext <- c(gzip = "gz", zstd = "zst", lz4 = "lz4")

# The payload of member `name` of fixtures/codecs/zstd.zip: the zstd frame
# the system's zstd wrote for it (APPNOTE.TXT 4.3.7: after the 30-byte
# local header, its name and its extra field).
zstd_payload <- function(name) {
  z <- read_bytes(test_path("fixtures-archive", "codecs", "zstd.zip"))
  u16 <- function(at) as.integer(z[at + 1L]) + 256L * as.integer(z[at + 2L])
  u32 <- function(at) sum(as.double(z[at + 1:4]) * 256^(0:3))
  at <- 0
  repeat {
    stopifnot(u32(at) == 0x04034b50)
    csize <- u32(at + 18)
    nlen <- u16(at + 26)
    start <- at + 30 + nlen + u16(at + 28)
    if (identical(rawToChar(z[at + 30 + seq_len(nlen)]), name)) {
      return(z[start + seq_len(csize)])
    }
    at <- start + csize
  }
}

# The decoded size of a compressed fixture: the plain tar it was made from.
codec_decoded_size <- function(f) {
  file.size(test_path("fixtures-archive", "tar", f))
}
