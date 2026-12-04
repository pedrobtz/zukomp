# Member paths (design section 6). The rules live in C, zuar_path_clean()
# in src/core/zuar_path.c, so the writer, the extractors of every format and
# the C core's own tests share one implementation; this is its R face.

# Member names and link targets reach C as UTF-8 bytes (design section 5),
# whatever the session's locale (#49). Each string of x as UTF-8, marked
# so, or NA where it has no UTF-8 form. Not enc2utf8(): in a locale that
# is not UTF-8 it turns a byte it cannot convert into the text "<c3>", so
# "caf\xc3\xa9" would become another name, silently.
#   - ASCII, or marked UTF-8: as it is;
#   - marked latin1: converted, as the marking says what its bytes are;
#   - marked "bytes": its bytes, read as UTF-8;
#   - native ("unknown"): its bytes in a UTF-8 locale; in any other,
#     converted from the locale's encoding by iconv(), and where that
#     fails (the C locale's ASCII has no byte above 127), its bytes when
#     they are well-formed UTF-8, as a file system holds such a name.
# The result is checked with validUTF8() by the caller, which refuses NA
# and ill-formed strings with _path.
# TRUE for each string whose bytes are all below 0x80 (NA gives TRUE for
# "NA"; callers mask it). A byte test, not grepl(): under a failed
# allocation R's regex engine errors "Out of memory" or crashes inside TRE
# instead of raising R's own condition (alloc-failure on #82).
is_ascii <- function(x) {
  vapply(x, function(s) all(charToRaw(s) < as.raw(128L)), NA, USE.NAMES = FALSE)
}

as_utf8 <- function(x) {
  x <- as.character(x)
  out <- x
  enc <- Encoding(x)
  ascii <- !is.na(x) & is_ascii(x)
  native <- !is.na(x) & !ascii & enc == "unknown"
  if (any(native) && !isTRUE(l10n_info()[["UTF-8"]])) {
    conv <- iconv(x[native], "", "UTF-8")
    fail <- is.na(conv)
    if (any(fail)) {
      as_is <- x[native][fail]
      conv[fail] <- ifelse(validUTF8(as_is), as_is, NA_character_)
    }
    out[native] <- conv
  }
  latin <- !is.na(x) & !ascii & enc == "latin1"
  if (any(latin)) {
    out[latin] <- iconv(x[latin], "latin1", "UTF-8")
  }
  bytes <- !is.na(x) & !ascii & enc == "bytes"
  if (any(bytes)) {
    out[bytes] <- vapply(x[bytes], function(s) rawToChar(charToRaw(s)), "", USE.NAMES = FALSE)
  }
  mark <- !is.na(out) & !ascii
  Encoding(out[mark]) <- "UTF-8"
  out
}

# The UTF-8 bytes of each string, as a list of raw vectors; raw(0) for one
# with no UTF-8 form (callers refuse those first).
utf8_raw <- function(x) {
  lapply(as_utf8(x), function(s) if (is.na(s)) raw(0) else charToRaw(s))
}

# For each name (character, UTF-8 or native): list(ok, reason, path), where
# path is the cleaned relative path in UTF-8 ("a/./b/" is "a/b"), NA where
# the name is refused, and reason names why ("" where it is not).
# `windows` adds the names Windows would alias; it defaults to the platform
# R runs on, and the tests pass both.
clean_paths <- function(names, windows = .Platform$OS.type == "windows") {
  raw <- utf8_raw(names)
  res <- .Call(C_zuarchive_path_clean, raw, isTRUE(windows))
  codes <- zuarchive_codes()
  reasons <- c(
    ZUAR_PATH_OK = "",
    ZUAR_PATH_EMPTY = "is empty once \".\" and empty components are dropped",
    ZUAR_PATH_NUL = "contains a NUL byte",
    ZUAR_PATH_BACKSLASH = "contains a backslash, a separator on Windows",
    ZUAR_PATH_ABSOLUTE = "is an absolute path",
    ZUAR_PATH_COLON = "contains a colon (a drive letter, or a Windows stream)",
    ZUAR_PATH_DOTDOT = "has a \"..\" component",
    ZUAR_PATH_RESERVED = "names a Windows device (CON, PRN, AUX, NUL, COM1, ...)",
    ZUAR_PATH_TRAILING = "has a component ending in a dot or a space, which Windows drops"
  )
  why <- reasons[match(res$reason, codes[names(reasons)])]
  list(
    ok = res$status == codes[["ZUAR_OK"]],
    reason = unname(why),
    path = res$path
  )
}

# TRUE for each x that is the directory of a path in `paths`: "a" for "a/b"
# and for "a/b/c". In byte order the paths that start with "x/" come straight
# after "x/", so the first path after it decides. One sort, so a name 32767
# directories deep costs what its bytes do; pasting every parent of it, as
# this once did, was quadratic in its depth (158 s for one 65535-byte name).
is_parent_dir <- function(x, paths) {
  if (length(x) == 0L || length(paths) == 0L) {
    return(logical(length(x)))
  }
  # Compared as UTF-8 bytes, which is the order the argument above needs:
  # the radix sort refuses an unmarked non-ASCII string, and startsWith()
  # refuses bytes, so the prefix test is substr() and ==, which take bytes.
  all <- enc2utf8(c(paste0(x, "/"), paths))
  Encoding(all) <- "bytes"
  n <- length(all)
  is_path <- rep(c(FALSE, TRUE), c(length(x), length(paths)))
  o <- order(all, method = "radix")
  sorted <- all[o]
  path <- is_path[o]
  # The position of the first path after each position, n + 1 for none.
  nxt <- rev(cummin(rev(ifelse(path, seq_len(n), n + 1L))))
  after <- c(nxt[-1L], n + 1L)
  hit <- !path & after <= n &
    substr(sorted[pmin(after, n)], 1L, nchar(sorted, "bytes")) == sorted
  out <- logical(n)
  out[o] <- hit
  out[seq_along(x)]
}

# A name or path for a message, quoted and escaped.
shown <- function(x) {
  encodeString(x, quote = "\"")
}

# For each symbolic link member at the cleaned path members[[i]] whose stored
# target is the raw vector targets[[i]]: list(ok, reason, target, resolved),
# from zuar_link_resolve() in src/core/zuar_path.c. target is the link's
# contents in plain form, resolved the cleaned path it points to from
# exdir; both NA where the target is refused, and reason says why.
resolve_links <- function(
  members,
  targets,
  windows = .Platform$OS.type == "windows"
) {
  raw <- utf8_raw(members)
  if (is.character(targets)) {
    targets <- utf8_raw(targets)
  }
  res <- .Call(C_zuarchive_link_resolve, raw, targets, isTRUE(windows))
  codes <- zuarchive_codes()
  reasons <- c(
    ZUAR_PATH_OK = "",
    ZUAR_PATH_EMPTY = "is empty",
    ZUAR_PATH_NUL = "contains a NUL byte",
    ZUAR_PATH_BACKSLASH = "contains a backslash, a separator on Windows",
    ZUAR_PATH_ABSOLUTE = "is an absolute path",
    ZUAR_PATH_COLON = "contains a colon (a drive letter, or a Windows stream)",
    ZUAR_PATH_DOTDOT = "has a \"..\" after a name, which could climb out through another link",
    ZUAR_PATH_RESERVED = "names a Windows device (CON, PRN, AUX, NUL, COM1, ...)",
    ZUAR_PATH_TRAILING = "has a component ending in a dot or a space, which Windows drops",
    ZUAR_PATH_OUTSIDE = "leads outside `exdir`, or to `exdir` itself"
  )
  why <- reasons[match(res$reason, codes[names(reasons)])]
  list(
    ok = res$status == codes[["ZUAR_OK"]],
    reason = unname(why),
    target = res$target,
    resolved = res$resolved
  )
}
