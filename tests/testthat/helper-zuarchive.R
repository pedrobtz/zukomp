# The archive layer's shared test helpers (from zuarchive, #208). In a
# helper file, not at the top of a test file, because the suite runs
# shuffled (devtools::test(shuffle = TRUE), tools/ci/run-tests.R).

fixture <- function(name) {
  test_path("fixtures-archive", name)
}

# Every byte the file holds, read to the end. Not file.size(): on Windows
# that is the size of a symbolic link itself (0), not of its target, so
# a read through a link would return nothing.
read_bytes <- function(path) {
  con <- file(path, "rb")
  on.exit(close(con))
  pieces <- list()
  size <- max(file.size(path), 0, na.rm = TRUE)
  repeat {
    piece <- readBin(con, "raw", max(size, 65536))
    if (length(piece) == 0L) {
      break
    }
    pieces[[length(pieces) + 1L]] <- piece
  }
  if (length(pieces) == 1L) pieces[[1L]] else do.call(c, c(list(raw(0)), pieces))
}

# The magic numbers, written out from the specifications rather than taken
# from zuarchive's C, so a test compares the two.
magic <- list(
  # APPNOTE.TXT 4.3.7: local file header signature 0x04034b50.
  zip_local = as.raw(c(0x50, 0x4b, 0x03, 0x04)),
  # APPNOTE.TXT 4.3.16: end of central directory signature 0x06054b50.
  zip_eocd = as.raw(c(0x50, 0x4b, 0x05, 0x06)),
  # [MS-CFB] 2.2: Header Signature.
  cfb = as.raw(c(0xd0, 0xcf, 0x11, 0xe0, 0xa1, 0xb1, 0x1a, 0xe1)),
  # POSIX.1-2017 pax, ustar Interchange Format: magic "ustar\0" at 257,
  # followed by version "00".
  tar_posix = c(charToRaw("ustar"), as.raw(0)),
  # GNU tar manual, Basic Tar Format: OLDGNU_MAGIC "ustar  \0", the magic
  # and version fields together.
  tar_gnu = c(charToRaw("ustar  "), as.raw(0))
)

# n filler bytes that are none of the magic numbers' bytes, with `bytes`
# placed at the 0-based offset `at`.
with_magic <- function(bytes, at, n) {
  out <- rep(as.raw(0x2e), n)
  if (length(bytes) > 0L) {
    end <- min(n, at + length(bytes))
    if (end > at) {
      out[(at + 1L):end] <- bytes[seq_len(end - at)]
    }
  }
  out
}

# The source tree's root, where tools/ and src/ live, or "" in an installed
# layout that has none. devtools::test() and tools/ci/run-tests.R run from
# the source tree; R CMD check runs in <pkg>.Rcheck/tests/testthat, with the
# unpacked source package in <pkg>.Rcheck/00_pkg_src/<pkg>.
source_root <- function() {
  candidates <- c(
    test_path("..", ".."),
    test_path("..", "..", "00_pkg_src", "zukomp")
  )
  for (dir in candidates) {
    if (file.exists(file.path(dir, "DESCRIPTION")) &&
      file.exists(file.path(dir, "src", "zuarchive.c"))) {
      return(normalizePath(dir))
    }
  }
  ""
}

# Path to the loaded shared object, zukomp's, which holds the archive layer.
zuarchive_dll_path <- function() {
  dll <- getLoadedDLLs()[["zukomp"]]
  if (is.null(dll)) {
    stop("the zukomp DLL is not loaded", call. = FALSE)
  }
  dll[["path"]]
}

# Is the loaded shared object instrumented (coverage or a sanitizer)? Its
# runtime then exports symbols of its own, so the exact-export check cannot
# hold. Decided from the object, as helper-abi.R's is_instrumented_build()
# does; named apart from it, as the two read the object differently.
zuar_is_instrumented_build <- function() {
  if (identical(Sys.getenv("R_COVR"), "true")) {
    return(TRUE)
  }
  nm <- Sys.which("nm")
  if (!nzchar(nm) || .Platform$OS.type == "windows") {
    return(FALSE)
  }
  args <- if (Sys.info()[["sysname"]] == "Darwin") "-g" else c("-D")
  syms <- suppressWarnings(system2(nm, c(args, shQuote(zuarchive_dll_path())),
    stdout = TRUE, stderr = FALSE
  ))
  any(grepl("gcov|__llvm_prof|asan|ubsan|tsan|msan|sancov", syms))
}

# archive_limits()'s arguments with their upper bounds (design section 6).
limit_args <- function() {
  list(
    max_entries = list(upper = as.double(.Machine$integer.max), whole = TRUE),
    max_member = list(upper = 2^53, whole = TRUE),
    max_total = list(upper = 2^53, whole = TRUE),
    max_ratio = list(upper = as.double(.Machine$integer.max), whole = FALSE),
    max_name = list(upper = as.double(.Machine$integer.max), whole = TRUE)
  )
}

# The limits C holds for a handle opened with them.
limits_in_c <- function(limits) {
  z <- archive_open(read_bytes(fixture("zip-empty.zip")), limits = limits)
  setNames(handle_info(z)$limits, names(limit_args()))
}

# Is this R running under valgrind? Valgrind preloads its own libraries into
# the process it runs, so their names are in LD_PRELOAD.
under_valgrind <- function() {
  grepl("vgpreload", Sys.getenv("LD_PRELOAD"), fixed = TRUE)
}

# The C compiler R builds packages with, as a command and its arguments.
r_cc <- function() {
  strsplit(
    trimws(system2(
      file.path(R.home("bin"), "R"),
      c("CMD", "config", "CC"),
      stdout = TRUE
    )),
    " "
  )[[1]]
}

# libzukomp.a, which holds the C interface (roadmap Stage 7; #208): the
# installed one, under lib${R_ARCH}, or the one the build left in the source
# tree; "" when neither exists.
zuarchive_archive_path <- function() {
  arch <- .Platform$r_arch
  lib <- if (nzchar(arch)) file.path("lib", arch) else "lib"
  installed <- system.file(lib, "libzukomp.a", package = "zukomp")
  if (nzchar(installed)) {
    return(installed)
  }
  root <- source_root()
  built <- if (nzchar(root)) file.path(root, "src", "libzukomp.a") else ""
  if (nzchar(built) && file.exists(built)) built else ""
}

# Compiles `code` with every warning an error, as C99 -pedantic unless
# `strict` is FALSE. Returns the compiler's output, with its exit status as
# the "status" attribute.
compile_probe <- function(code, flags = character(), strict = TRUE) {
  cc <- r_cc()
  dir <- withr::local_tempdir(.local_envir = parent.frame())
  src <- file.path(dir, "probe.c")
  writeLines(code, src)
  suppressWarnings(system2(
    cc[[1]],
    c(cc[-1], if (strict) c("-std=c99", "-pedantic"), "-Wall", "-Wextra",
      "-Werror", "-fsyntax-only", flags, shQuote(src)),
    stdout = TRUE,
    stderr = TRUE
  ))
}

# A snapshot's `transform`: the working directory, as a message shows it
# (normalised, and escaped by encodeString() where Windows has
# backslashes), becomes "<wd>", so a snapshot reads the same everywhere.
scrub_wd <- function(lines) {
  wd <- normalizePath(getwd(), mustWork = FALSE)
  for (form in unique(c(encodeString(wd), wd, normalizePath(wd, "/", FALSE)))) {
    lines <- gsub(form, "<wd>", lines, fixed = TRUE)
  }
  gsub("<wd>\\\\", "<wd>/", lines, fixed = TRUE)
}

# The directories above each path, spelled out: "a/b/c" gives "a" and "a/b".
# The oracle for is_parent_dir(); quadratic in a path's depth, so only for
# short paths.
naive_parents <- function(paths) {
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
