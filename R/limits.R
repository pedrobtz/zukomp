#' Limits for reading hostile archives
#'
#' Every reader treats its input as hostile. `archive_limits()` collects the
#' bounds it enforces, for [archive_open()] to attach to a handle; the
#' readers ([archive_list()], [archive_read()], [archive_stream()] and
#' [archive_extract()]) check every member against them before handing over
#' its bytes.
#'
#' @param max_entries Most members an archive may hold. A whole number from 1
#'   to `.Machine$integer.max`.
#' @param max_member Most uncompressed bytes of any one member. A whole
#'   number from 1 to 2^53, the largest a double holds exactly.
#' @param max_total Most uncompressed bytes of all members together. A whole
#'   number from 1 to 2^53. For a tar compressed with gzip, zstd or lz4 it
#'   also bounds every byte the stream decodes to, headers and padding
#'   included, counted as they are decoded.
#' @param max_ratio Largest ratio of a member's uncompressed bytes to its
#'   compressed bytes. A number from 1 to `.Machine$integer.max`; it need not
#'   be whole. DEFLATE cannot exceed about 1032:1, so the default stops a
#'   member compressed near that bound. tar and Compound File members are
#'   not compressed, so it does not apply to them; for a tar compressed
#'   with gzip, zstd or lz4 it bounds the bytes the whole stream decodes to
#'   over the compressed file's, counted as they are decoded.
#' @param max_name Most bytes in a member name. A whole number from 1 to
#'   `.Machine$integer.max`.
#'
#' @return A list of class `zuarchive_limits` holding the five limits as
#'   doubles, in the order of the arguments.
#'
#' @section Conditions:
#' A value that is missing (`NA`, `NaN`), not a single number, infinite,
#' fractional where a whole number is required, or outside its range raises
#' an error of class `zuarchive_error_limit`, which inherits from
#' `zuarchive_error`.
#'
#' @seealso [archive_open()]
#' @export
#' @examples
#' archive_limits()
#' archive_limits(max_member = 64 * 1024^2, max_ratio = 100)
archive_limits <- function(max_entries = 1e6,
                           max_member = 2^30,
                           max_total = 2^32,
                           max_ratio = 1000,
                           max_name = 4096) {
  structure(
    list(
      max_entries = check_limit(max_entries, "max_entries", .Machine$integer.max),
      max_member = check_limit(max_member, "max_member", 2^53),
      max_total = check_limit(max_total, "max_total", 2^53),
      max_ratio = check_limit(max_ratio, "max_ratio", .Machine$integer.max,
        whole = FALSE
      ),
      max_name = check_limit(max_name, "max_name", .Machine$integer.max)
    ),
    class = "zuarchive_limits"
  )
}

# One limit: a single non-missing finite number in [1, upper], whole unless
# whole = FALSE. Returned as a double, the type C reads, so a value past
# .Machine$integer.max arrives unchanged rather than coerced to NA.
check_limit <- function(value, name, upper, whole = TRUE,
                        call = sys.call(-1L)) {
  ok <- (is.double(value) || is.integer(value)) && is.null(dim(value)) &&
    length(value) == 1L && !is.na(value) && is.finite(value) &&
    value >= 1 && value <= upper && (!whole || value == trunc(value))
  if (!ok) {
    zuarchive_abort(
      "limit",
      sprintf(
        "`%s` must be a single %snumber from 1 to %s.",
        name, if (whole) "whole " else "",
        sprintf("%.0f", upper)
      ),
      limit = name,
      call = call
    )
  }
  as.double(value)
}

# The limits as the double vector C reads, after checking them again: a
# zuarchive_limits object is a list anyone can edit.
limits_vector <- function(limits, call = sys.call(-1L)) {
  fields <- c("max_entries", "max_member", "max_total", "max_ratio", "max_name")
  if (!inherits(limits, "zuarchive_limits") || !is.list(limits) ||
    !identical(names(limits), fields)) {
    zuarchive_abort(
      "limit",
      "`limits` must be made by archive_limits().",
      limit = NA_character_,
      call = call
    )
  }
  checked <- do.call(archive_limits, unclass(limits))
  vapply(checked, identity, numeric(1))
}

#' @export
print.zuarchive_limits <- function(x, ...) {
  cat("<zuarchive_limits>\n")
  # Whole limits in plain digits, whatever `digits` and `scipen` say; the
  # ratio, which may be fractional, to 15 significant digits.
  values <- vapply(x, function(v) {
    if (v == trunc(v)) sprintf("%.0f", v) else format(v, digits = 15, scientific = FALSE)
  }, "")
  cat(paste0("  ", format(names(values)), " ", values), sep = "\n")
  invisible(x)
}
