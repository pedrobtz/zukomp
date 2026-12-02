# Member paths (design section 6). The rules live in C, zuar_path_clean()
# in src/core/zuar_path.c, so the writer, the extractors of every format and
# the C core's own tests share one implementation; this is its R face.

# For each name (character, UTF-8 or native): list(ok, reason, path), where
# path is the cleaned relative path in UTF-8 ("a/./b/" is "a/b"), NA where
# the name is refused, and reason names why ("" where it is not).
# `windows` adds the names Windows would alias; it defaults to the platform
# R runs on, and the tests pass both.
clean_paths <- function(names, windows = .Platform$OS.type == "windows") {
  raw <- lapply(enc2utf8(names), charToRaw)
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

# The directories above each of the cleaned paths: "a/b/c" gives "a" and
# "a/b".
path_parents <- function(paths) {
  parts <- strsplit(paths, "/", fixed = TRUE)
  unique(unlist(lapply(parts, function(p) {
    if (length(p) < 2L) {
      return(character(0))
    }
    vapply(
      seq_len(length(p) - 1L),
      function(k) paste(p[seq_len(k)], collapse = "/"),
      ""
    )
  })))
}

# A name or path for a message, quoted and escaped.
shown <- function(x) {
  encodeString(x, quote = "\"")
}
