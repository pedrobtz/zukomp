# The archive layer's C table through the registered route (#208). See
# src/archive.c.

#' The archive table's ABI version, struct size and `abi()`
#' @return A double vector of length 3, or `NULL` when `zuarchive_api()`
#'   returns `NULL`.
#' @export
archive_api_via_c <- function() {
  .Call(zukomptest_archive_api)
}

#' Every member of an archive, read through the archive table
#' @param bytes Raw vector: the archive.
#' @return A list of raw vectors named by member, `NULL` for a member that
#'   is not a file.
#' @export
archive_members_via_c <- function(bytes) {
  .Call(zukomptest_archive_members, bytes)
}
