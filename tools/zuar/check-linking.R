# Run by tools/check-linking.sh, twice:
#
#   Rscript tools/check-linking.R record <fixtures> <out.rds>
#     zuarchive installed: every member of the ZIP and Compound File
#     fixtures below is read by archive_read() (the oracle) and by
#     tools/zuarchivelink, which links libzuarchive.a; the two must be
#     identical, and archive_read()'s bytes are saved.
#
#   Rscript tools/check-linking.R replay <fixtures> <out.rds>
#     zuarchive moved out of the library path: zuarchivelink must read the
#     same bytes again, from paths and from memory, whole and in chunks,
#     with neither zuarchive nor zukomp loaded.
args <- commandArgs(trailingOnly = TRUE)
mode <- args[[1]]
fixtures <- args[[2]]
rds <- args[[3]]

library(zuarchivelink)

files <- file.path(fixtures, c(
  "zip-one.zip", "go/test.zip", "go/zip64.zip", "codecs/zstd.zip",
  "cfb/v3-tree.cfb", "cfb/v4-tree.cfb", "cfb/zuxlsx/legacy.xls",
  "cfb/zuxlsx/two-sheets-encrypted.xlsx", "tar/gnu.tar", "codecs/gnu.tar.zst"
))
stopifnot(all(file.exists(files)))

read_all <- function(f) {
  bytes <- readBin(f, "raw", file.size(f))
  names <- link_list(f)
  stopifnot(identical(names, link_list(bytes)))
  out <- list()
  for (name in names) {
    whole <- tryCatch(link_read(f, name), error = function(e) NULL)
    if (is.null(whole)) {
      out[[name]] <- NA
      next
    }
    stopifnot(
      identical(link_read(bytes, name), whole),
      identical(link_read(f, name, chunk = 7), whole),
      identical(link_read(bytes, name, chunk = 4096), whole)
    )
    if (startsWith(name, "Root Entry/")) {
      stopifnot(identical(
        link_cfb_stream(bytes, sub("^Root Entry/", "", name)), whole
      ))
    }
    out[[name]] <- whole
  }
  out
}

got <- lapply(files, read_all)
names(got) <- basename(files)
stopifnot(identical(link_table(), c(1L, 1L, 1L, 1L)))

if (mode == "record") {
  library(zuarchive)
  for (i in seq_along(files)) {
    z <- archive_open(files[[i]])
    lst <- archive_list(z)
    stopifnot(identical(names(got[[i]]), lst$name))
    for (name in lst$name) {
      want <- tryCatch(archive_read(z, name), error = function(e) NA)
      if (!identical(got[[i]][[name]], want)) {
        stop("zuarchivelink and archive_read() disagree on ", name, " in ",
             files[[i]])
      }
    }
  }
  n <- sum(vapply(got, function(x) sum(!vapply(x, identical, NA, NA)), 0))
  stopifnot(n > 50)
  saveRDS(got, rds)
  cat("==> zuarchivelink reads", n, "members as archive_read() does\n")
} else {
  if (nzchar(system.file(package = "zuarchive"))) {
    stop("zuarchive is still reachable at ", system.file(package = "zuarchive"),
         "; this step proves nothing while it is")
  }
  want <- readRDS(rds)
  stopifnot(identical(got, want))
  loaded <- intersect(c("zuarchive", "zukomp"), loadedNamespaces())
  if (length(loaded) > 0L) {
    stop("loaded: ", paste(loaded, collapse = ", "))
  }
  cat("==> zuarchivelink reads the same bytes with zuarchive uninstalled\n")
}
