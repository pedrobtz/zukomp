#' Identify the codec that produced a compressed stream
#'
#' Detection is a property of the codec registry, not a hardcoded list: a
#' codec registered by another package becomes detectable as soon as it
#' advertises magic bytes.
#'
#' `gzip`, `zstd`, `lz4-frame` and `snappy-frame` are recognised by their
#' magic bytes (`1f 8b`, `28 b5 2f fd`, `04 22 4d 18`, and Snappy's stream
#' identifier `ff 06 00 00 73 4e 61 50 70 59`).
#'
#' Not every format can be detected. Raw DEFLATE, raw LZ4 blocks
#' (`lz4-block`), raw Snappy (`snappy-raw`) and brotli have no header to recognise, so
#' they return `NA` and must be named explicitly. This is deliberate: guessing wrong for a
#' headerless format means silently returning the wrong bytes.
#'
#' `zlib` is recognised by a header *predicate* rather than a constant, so
#' it carries a small false-positive rate -- roughly one arbitrary byte pair
#' in a thousand looks like a valid zlib header. Codecs with real magic are
#' always tested first.
#'
#' @param x A raw vector; only the leading bytes are examined.
#' @return The codec's name, or `NA_character_` if nothing matched.
#' @seealso [komp_codecs()], whose `detectable` column says which codecs can
#'   be found this way.
#' @export
#' @examples
#' komp_detect(komp_compress(charToRaw("hello"), "gzip"))
#' komp_detect(komp_compress(charToRaw("hello"), "zlib"))
#' komp_detect(komp_compress(charToRaw("hello"), "zstd"))
#'
#' # headerless formats are not guessed at
#' komp_detect(komp_compress(charToRaw("hello"), "deflate-raw"))
komp_detect <- function(x) {
  zu_check_raw(x)
  .Call(zukomp_detect, x)
}
