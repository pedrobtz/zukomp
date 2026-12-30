# Conditions (design section 6). C returns status codes; R raises the
# conditions, through this one helper, so every refusal has the same shape:
# class c("zuarchive_error_<kind>", "zuarchive_error", "error", "condition"),
# a one-line message that may be reworded, and fields callers can branch on.
# The class is the contract, never the message. No cli or rlang: design D5
# leaves zuarchive with no Imports.

# The subclasses of design section 6, matching the vocabulary anydoc exposes.
zuarchive_error_kinds <- c(
  "format",
  "malformed",
  "encrypted",
  "limit",
  "path",
  "crc",
  "not_found"
)

# kind = NULL raises the parent class alone: a handle that is not live
# (released, or restored by unserialize()) is no failure of the archive.
zuarchive_abort <- function(kind, message, ..., call = sys.call(-1L)) {
  if (
    !is.null(kind) &&
      !(is.character(kind) &&
        length(kind) == 1L &&
        kind %in% zuarchive_error_kinds)
  ) {
    stop("internal error: unknown zuarchive_error kind", call. = FALSE)
  }
  cond <- structure(
    class = c(
      if (!is.null(kind)) paste0("zuarchive_error_", kind),
      "zuarchive_error",
      "error",
      "condition"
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
  values <- unname(codes[c(
    "ZUAR_FORMAT_ZIP",
    "ZUAR_FORMAT_TAR",
    "ZUAR_FORMAT_CFB"
  )])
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
#
# `member` (the member name asked for) and `delivered` (the bytes a reader
# handed over before it failed) are added to the condition when given, and
# a limit's refusal names the limit in `limit`, as archive_limits() does.
abort_status <- function(
  status,
  path = NA_character_,
  call = sys.call(-1L),
  member = NULL,
  delivered = NULL,
  format = "zip"
) {
  cfb <- identical(format, "cfb")
  tar <- identical(format, "tar")
  errors <- zuarchive_codes()
  errors <- errors[startsWith(names(errors), "ZUAR_E_")]
  name <- names(errors)[match(status, errors)]
  # A status no case below words: still a zuarchive_error, with no
  # subclass, so a caller's handler sees it (#52).
  unexpected <- function() {
    zuarchive_abort(
      NULL,
      sprintf(
        paste0(
          "zuarchive's C core refused with status %s while reading %s. ",
          "This is a bug in zuarchive: please report it."
        ),
        if (is.na(name)) as.character(status) else name,
        if (is.na(path)) "the archive" else encodeString(path, quote = "\"")
      ),
      path = path,
      member = member,
      call = call
    )
  }
  if (is.na(name)) {
    unexpected()
  }
  shown <- if (is.na(path)) "the archive" else encodeString(path, quote = "\"")
  what <- if (is.null(member)) {
    shown
  } else {
    paste0("member ", encodeString(member, quote = "\""), " of ", shown)
  }
  abort <- function(kind, message, ...) {
    zuarchive_abort(
      kind,
      message,
      path = path,
      member = member,
      delivered = delivered,
      ...,
      call = call
    )
  }
  if (startsWith(name, "ZUAR_E_LIMIT_")) {
    limit <- paste0("max_", tolower(sub("^ZUAR_E_LIMIT_", "", name)))
    return(abort(
      "limit",
      paste0(
        "Refusing ",
        what,
        ": it exceeds `",
        limit,
        "` (",
        limit_units[[limit]],
        "). See archive_limits()."
      ),
      limit = limit
    ))
  }
  switch(
    name,
    ZUAR_E_OPEN = abort(
      "not_found",
      paste0("Cannot open ", shown, ": it does not exist or is not readable.")
    ),
    ZUAR_E_READ = abort("not_found", paste0("Cannot read ", shown, ".")),
    ZUAR_E_CHANGED = abort(
      "format",
      paste0(
        "The bytes of ",
        shown,
        " no longer have the format they had when ",
        "the handle was opened."
      )
    ),
    ZUAR_E_CLOSED = zuarchive_abort(
      NULL,
      paste0(
        "The archive handle is not open: it was released, or restored by ",
        "unserialize() or readRDS(). Open the archive again."
      ),
      call = call
    ),
    ZUAR_E_MALFORMED = abort(
      "malformed",
      paste0(
        "Cannot read ",
        what,
        if (cfb) {
          paste0(
            ": it is malformed (a header the format does not allow, a ",
            "sector chain that loops or leaves the file, a directory tree ",
            "that is not a tree, or a size its sectors cannot hold)."
          )
        } else if (tar) {
          paste0(
            ": it is malformed (a header whose checksum or numeric fields ",
            "are wrong, a pax record that lies about its length, a member ",
            "cut short by the end of the input, a pax or GNU long-name ",
            "record with no member after it, or a gzip, zstd or lz4 stream ",
            "that is corrupt, cut short or followed by other bytes)."
          )
        } else {
          paste0(
            ": it is malformed (a truncated or ",
            "inconsistent central directory, overlapping or out-of-bounds ",
            "members, or compressed data that does not decode to the size ",
            "declared)."
          )
        }
      )
    ),
    ZUAR_E_ENCRYPTED = abort(
      "encrypted",
      paste0(
        "Cannot read ",
        what,
        ": it is encrypted, which zuarchive does not read."
      )
    ),
    ZUAR_E_UNSUPPORTED = abort(
      "format",
      paste0(
        "Cannot read ",
        what,
        if (tar) {
          paste0(
            ": it is a sparse file, or a device, FIFO or other member that ",
            "is not a file, directory or link, which zuarchive does not read."
          )
        } else {
          paste0(
            ": it uses a compression method or feature ",
            "zuarchive does not read (it reads stored, DEFLATE and ",
            "Zstandard members)."
          )
        }
      )
    ),
    ZUAR_E_COMPRESSED = abort(
      "format",
      paste0(
        "Cannot read ",
        shown,
        ": it is compressed with bzip2, xz or compress, which zuarchive ",
        "does not read (it reads a tar compressed with gzip, zstd or lz4). ",
        "Decompress it first."
      )
    ),
    ZUAR_E_PRIVILEGE = abort(
      "path",
      paste0(
        "Cannot create ",
        if (is.null(member)) "a symbolic link from " else "the symbolic link ",
        what,
        ": this process may not create symbolic links (on Windows, that ",
        "takes the SeCreateSymbolicLinkPrivilege privilege or Developer ",
        "Mode). Extract with links = FALSE to refuse links instead."
      )
    ),
    ZUAR_E_CRC = abort(
      "crc",
      if (tar) {
        paste0(
          "The bytes of ", what, " do not match the checksum of the gzip, ",
          "zstd or lz4 stream that holds them."
        )
      } else {
        paste0("The bytes of ", what, " do not match their CRC-32.")
      }
    ),
    ZUAR_E_NO_MEMBER = abort(
      "not_found",
      if (is.null(member)) {
        paste0("No member of ", shown, " has the name asked for.")
      } else {
        paste0(
          "No member of ",
          shown,
          " is named ",
          encodeString(member, quote = "\""),
          "."
        )
      }
    ),
    ZUAR_E_DUPLICATE = abort(
      "malformed",
      paste0(
        "More than one member of ",
        shown,
        if (is.null(member)) " has one name" else
          paste0(" is named ", encodeString(member, quote = "\"")),
        if (cfb) " (names differing only in case are one name)",
        "; readers disagree on which ",
        "one that name means, so zuarchive reads neither."
      )
    ),
    ZUAR_E_NAME = abort(
      "path",
      paste0(
        "A member name in ",
        shown,
        if (cfb) " is empty or contains a NUL character or a \"/\"." else
          " contains a NUL byte."
      )
    ),
    ZUAR_E_PATH = abort(
      "path",
      paste0("Refusing ", what, ": its name is not a safe relative path.")
    ),
    ZUAR_E_EXISTS = abort(
      "path",
      paste0(
        "Refusing to write ",
        what,
        ": something is already where it would go."
      )
    ),
    ZUAR_E_WRITE = zuarchive_abort(
      NULL,
      paste0("Cannot write ", what, "."),
      path = path,
      member = member,
      call = call
    ),
    ZUAR_E_UNWRITABLE = abort(
      "format",
      paste0("Cannot write ", what, " as a ZIP member.")
    ),
    ZUAR_E_NOMEM = stop("zuarchive: out of memory", call. = FALSE),
    unexpected()
  )
}

# The unit of each limit, for the refusal's message.
limit_units <- c(
  max_entries = "members in the archive",
  max_member = "uncompressed bytes of one member",
  max_total = paste0(
    "uncompressed bytes of all members; of a tar in gzip, zstd or lz4, ",
    "every byte it decodes to"
  ),
  max_ratio = paste0(
    "uncompressed over compressed bytes of one member; of a tar in gzip, ",
    "zstd or lz4, the bytes it decodes to over its own"
  ),
  max_name = "bytes in one member name"
)
