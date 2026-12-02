# Conditions (design section 6). C returns status codes; R raises the
# conditions, through this one helper, so every refusal has the same shape:
# class c("zuarchive_error_<kind>", "zuarchive_error", "error", "condition"),
# a one-line message that may be reworded, and fields callers can branch on.
# The class is the contract, never the message. No cli or rlang: design D5
# leaves zuarchive with no Imports.

# The subclasses of design section 6, matching the vocabulary anydoc exposes.
zuarchive_error_kinds <- c(
  "format", "malformed", "encrypted", "limit", "path", "crc", "not_found"
)

# kind = NULL raises the parent class alone: a handle that is not live
# (released, or restored by unserialize()) is no failure of the archive.
zuarchive_abort <- function(kind, message, ..., call = sys.call(-1L)) {
  if (!is.null(kind) && !(is.character(kind) && length(kind) == 1L &&
    kind %in% zuarchive_error_kinds)) {
    stop("internal error: unknown zuarchive_error kind", call. = FALSE)
  }
  cond <- structure(
    class = c(
      if (!is.null(kind)) paste0("zuarchive_error_", kind),
      "zuarchive_error", "error", "condition"
    ),
    list(message = message, call = call, ...)
  )
  stop(cond)
}

# zuar_core.h's enum values by name, read from C once so that a renumbering
# there cannot silently remap a condition here.
zuarchive_codes <- local({
  cache <- NULL
  function() {
    if (is.null(cache)) {
      cache <<- .Call(C_zuarchive_codes)
    }
    cache
  }
})

zuarchive_code <- function(name) {
  zuarchive_codes()[[name]]
}

# The format names by core enum value; NA for ZUAR_FORMAT_NONE.
format_name <- function(code) {
  codes <- zuarchive_codes()
  names <- c("zip", "tar", "cfb")
  values <- unname(codes[c("ZUAR_FORMAT_ZIP", "ZUAR_FORMAT_TAR", "ZUAR_FORMAT_CFB")])
  out <- names[match(code, values)]
  if (is.na(out) && code != codes[["ZUAR_FORMAT_NONE"]]) {
    stop("internal error: unknown format code ", code, call. = FALSE)
  }
  out
}

format_code <- function(name) {
  zuarchive_code(paste0("ZUAR_FORMAT_", toupper(name)))
}

# Raises the condition for a failed status from reading `path`, or from using
# a handle. ZUAR_E_ARG and ZUAR_E_NOMEM mean the R layer passed something it
# should not have, or the system is out of memory: neither is the archive's
# fault, so neither has a subclass of design section 6.
abort_status <- function(status, path = NA_character_, call = sys.call(-1L)) {
  errors <- zuarchive_codes()
  errors <- errors[startsWith(names(errors), "ZUAR_E_")]
  name <- names(errors)[match(status, errors)]
  if (is.na(name)) {
    stop("internal error: unexpected status ", status, call. = FALSE)
  }
  shown <- if (is.na(path)) "the archive" else encodeString(path, quote = "\"")
  switch(
    name,
    ZUAR_E_OPEN = zuarchive_abort(
      "not_found",
      paste0("Cannot open ", shown, ": it does not exist or is not readable."),
      path = path, call = call
    ),
    ZUAR_E_READ = zuarchive_abort(
      "not_found",
      paste0("Cannot read ", shown, "."),
      path = path, call = call
    ),
    ZUAR_E_CHANGED = zuarchive_abort(
      "format",
      paste0(
        "The bytes of ", shown, " no longer have the format they had when ",
        "the handle was opened."
      ),
      path = path, call = call
    ),
    ZUAR_E_CLOSED = zuarchive_abort(
      NULL,
      paste0(
        "The archive handle is not open: it was released, or restored by ",
        "unserialize() or readRDS(). Open the archive again."
      ),
      call = call
    ),
    ZUAR_E_NOMEM = stop("zuarchive: out of memory", call. = FALSE),
    stop("internal error: unexpected status ", status, call. = FALSE)
  )
}
