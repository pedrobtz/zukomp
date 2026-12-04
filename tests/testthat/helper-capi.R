# The C interface (inst/include/zuarchive.h, roadmap Stage 7) driven from R
# through the table R_GetCCallable() resolves, as a package with Imports:
# zuarchive reaches it. C_zuarchive_capi_read is a test probe in
# src/zuarchive.c; it opens, does one thing and closes.


capi_status <- function(code) {
  codes <- zuarchive_codes()
  codes <- codes[startsWith(names(codes), "ZUAR_OK") |
    startsWith(names(codes), "ZUAR_E_")]
  names(codes)[match(code, codes)]
}

# mode: "read" (zuar_archive_read), "pull" (zuar_member_read in pieces
# of chunk; "pull_short" asks one byte less the second time), "stream"
# (zuar_archive_stream with
# chunk), "cfb" (zuar_archive_cfb_stream, name below the root), "list".
capi <- function(src, name = "", mode = "read", chunk = 0,
                 limits = archive_limits()) {
  modes <- c(read = 0L, stream = 1L, cfb = 2L, list = 3L, pull = 4L, pull_short = 5L)
  out <- .Call(
    C_zuarchive_capi_read,
    src,
    charToRaw(enc2utf8(name)),
    modes[[mode]],
    as.double(chunk),
    limits_vector(limits)
  )
  if (mode == "list" && length(out) == 6L) {
    names(out) <- c("status", "name", "size", "compressed", "type", "mtime")
  } else {
    names(out) <- c("status", "bytes", "delivered", "chunks", "ragged")
  }
  out$status <- capi_status(out$status)
  out
}

# The condition class archive_read() raises for a C status, through the
# same abort_status() the R readers use.
capi_class <- function(status, format) {
  code <- zuarchive_codes()[[status]]
  tryCatch(
    abort_status(code, format = format),
    error = function(e) class(e)[[1L]]
  )
}

# What archive_read() gives: the bytes, or the class of its condition.
r_read <- function(z, name) {
  tryCatch(archive_read(z, name), error = function(e) class(e)[[1L]])
}

capi_types <- c("file", "directory", "symlink", "hardlink", "other")

# Every fixture file the readers are tested on: ZIP, tar, Compound File,
# compressed tar, the Go corpora and the hostile ones.
capi_fixtures <- function() {
  dirs <- c("", "cfb", "cfb/zuxlsx", "codecs", "go", "go-tar", "hostile",
            "tar", "fuzz")
  files <- unlist(lapply(dirs, function(d) {
    list.files(fixture(d), full.names = TRUE, recursive = FALSE)
  }))
  files <- files[!dir.exists(files) & basename(files) != "PROVENANCE"]
  files[file.size(files) <= 4 * 1024^2]
}

# The piece sizes test-pull.R pulls a member of size bytes in: a byte, an
# odd size, a page, more than tinfl's window, and the whole member.
pull_chunks <- function(size) {
  unique(c(1, 7, 4096, 65536, max(size, 1)))
}
