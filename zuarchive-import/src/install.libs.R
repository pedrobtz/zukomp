## Installs the shared object, and beside it the static archive of the C
## interface, libzuarchive.a (roadmap Stage 7, design section 5), as
## zukomp's src/install.libs.R installs libzukomp.a. The header,
## inst/include/zuarchive.h, is installed by R's own inst step.
##
## Defining this file stops R from installing the shared object by itself
## (Writing R Extensions 1.2.1.1), so the first copy below is not optional.

install_or_stop <- function(from, to, what) {
  dir.create(to, recursive = TRUE, showWarnings = FALSE)
  ## file.copy() returns a logical per file and never signals: unchecked,
  ## a package installs with a piece silently missing.
  ok <- file.copy(from, to, overwrite = TRUE)
  if (length(ok) == 0L || !all(ok)) {
    stop("zuarchive: failed to install ", what, " into ", to)
  }
  invisible(TRUE)
}

libs <- file.path(R_PACKAGE_DIR, paste0("libs", R_ARCH))
install_or_stop(Sys.glob(paste0("*", SHLIB_EXT)), libs, "the shared object")
if (file.exists("symbols.rds")) {
  install_or_stop("symbols.rds", libs, "symbols.rds")
}

## Object code, so it goes under R_ARCH as the shared object does: plain
## lib/ on single-arch Unix, lib/x64 on Windows. A consumer's ./configure
## finds it with system.file("lib", .Platform$r_arch, package = "zuarchive"),
## falling back to system.file("lib", package = "zuarchive").
lib <- file.path(R_PACKAGE_DIR, paste0("lib", R_ARCH))
install_or_stop(
  "libzuarchive.a", lib,
  "libzuarchive.a (src/Makevars should have built it)"
)
