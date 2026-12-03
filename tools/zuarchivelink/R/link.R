# Thin wrappers over src/consume.c. `src` is a path or a raw vector; a
# member name is given as a string and passed as its UTF-8 bytes.

check_status <- function(out) {
  if (is.integer(out)) {
    stop("zuarchive C interface: ", .Call(zl_status_string, out),
         " (status ", out, ")", call. = FALSE)
  }
  out
}

name_bytes <- function(name) charToRaw(enc2utf8(name))

link_list <- function(src) {
  check_status(.Call(zl_list, src))
}

link_read <- function(src, name, chunk = NA) {
  check_status(.Call(zl_read, src, name_bytes(name), as.double(chunk)))
}

link_cfb_stream <- function(src, name) {
  check_status(.Call(zl_cfb_stream, src, name_bytes(name)))
}

link_table <- function() {
  .Call(zl_table)
}
