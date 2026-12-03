# zukomp's codecs through zukomp_static_api() (#173), the table libzukomp.a
# defines. See src/codec_consume.c. Nothing here touches zukomp either.

static_table <- function() {
  .Call(C_static_table)
}

static_compress <- function(bytes, codec, level = NULL) {
  zl_classed(.Call(C_static_compress, bytes, codec,
                   if (is.null(level)) NULL else as.integer(level)))
}

static_decompress <- function(bytes, codec, cap, max_output = 0,
                              expected_size = NULL) {
  zl_classed(.Call(C_static_decompress, bytes, codec, as.double(cap),
                   as.double(max_output),
                   if (is.null(expected_size)) NULL else as.double(expected_size)))
}

static_decode_stream <- function(bytes, codec, cap, chunk = 1L,
                                 out_chunk = 65536L, max_output = 0) {
  zl_classed(.Call(C_static_decode_stream, bytes, codec, as.double(chunk),
                   as.double(out_chunk), as.double(cap), as.double(max_output)))
}
