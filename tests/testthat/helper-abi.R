# Symbol-audit helper. Lives in a helper file rather than at the top of
# test-abi.R because testthat's parallel workers source helper-*.R but do not
# share a test file's file-scope definitions.

# Two views of the installed zukomp shared object, because since #34 they
# answer different questions and must not be confused.
#
#   exported_symbols()  what the object *exports*: R_init_zukomp and nothing
#                       else, with $(C_VISIBILITY) in src/Makevars.
#   compiled_symbols()  what the object *contains*, hidden symbols included.
#                       Every "no ZIP / PNG / zlib-ABI code in zukomp.so"
#                       audit reads this one.
#
# The split exists because the audits used to read the export list, and that
# was sound only while everything was exported. With miniz hidden, "no mz_zip
# symbol is exported" is true whether or not the ZIP reader is compiled in --
# an audit its own subject satisfies. compiled_symbols() therefore carries a
# positive control: it must see tinfl_decompress, which zukomp.so cannot work
# without, before any caller may conclude from the *absence* of a name.
#
# Both skip rather than fail wherever the toolchain cannot answer.

zukomp_dll_path <- function() {
  dll <- getLoadedDLLs()[["zukomp"]]
  skip_if(is.null(dll), "zukomp DLL is not loaded")
  path <- dll[["path"]]
  skip_if(!file.exists(path), "zukomp shared object not found on disk")
  path
}

run_nm <- function(args) {
  nm <- Sys.which("nm")
  skip_if(!nzchar(nm), "nm is not available on this platform")
  syms <- suppressWarnings(
    system2(nm, c(args, shQuote(zukomp_dll_path())),
            stdout = TRUE, stderr = FALSE)
  )
  skip_if(!is.character(syms) || length(syms) == 0L, "nm produced no output")
  syms
}

# Defined symbols in the dynamic symbol table. -D reads .dynsym on ELF, which
# is what the loader binds against; Mach-O has no separate table, and -gU is
# its "external and defined". Windows is skipped: R exports from a .def file
# there and $(C_VISIBILITY) is empty, so the export set is not this build's
# to control -- and R's Windows toolchain strips the DLL besides.
exported_symbols <- function() {
  skip_on_os("windows")
  if (Sys.info()[["sysname"]] == "Darwin") {
    run_nm("-gU")
  } else {
    run_nm(c("-D", "--defined-only"))
  }
}

# Symbols the object needs from elsewhere -- libc, R -- which is what CRAN's
# compiled-code check reads for abort(), printf() and friends.
undefined_symbols <- function() {
  skip_on_os("windows")
  run_nm("-u")
}

# Every defined symbol, local ones included: -U / --defined-only without -g.
# Hidden symbols survive linking as locals in the ordinary symbol table, so
# they are listed unless the object was stripped -- and a stripped object is
# exactly what the positive control catches, as a skip ("cannot answer")
# rather than as a pass.
compiled_symbols <- function() {
  syms <- if (Sys.info()[["sysname"]] == "Darwin") {
    run_nm("-U")
  } else {
    run_nm("--defined-only")
  }
  skip_if(!any(grepl("\\b_?tinfl_decompress$", syms)),
          "symbol table does not list miniz's own functions (stripped?)")
  syms
}

# Is this build instrumented? It matters for exactly one assertion, the exact
# export set: a coverage or sanitizer runtime linked into the object exports
# symbols of its own. Decided from what the object exports rather than from
# how the job was configured -- the same rule zucrypt's helper uses.
is_instrumented_build <- function() {
  if (identical(Sys.getenv("R_COVR"), "true")) {
    return(TRUE)
  }
  syms <- tryCatch(exported_symbols(), condition = function(e) character())
  # On macOS the sanitizer runtimes are dylibs, so an instrumented zukomp.so
  # may export none of their names; the archive's objects still reference
  # them.
  # (Not condition = : archive_symbols() signals an expectation on success.)
  syms <- c(syms, tryCatch(archive_undefined(),
                           skip = function(e) character(),
                           error = function(e) character()))
  # Not only the __asan_ prefix: an ASan build also exports the linker's
  # section bounds __start_asan_globals and __stop_asan_globals, which carry
  # no such prefix. Matching `__asan_` alone let the R-hub clang-asan leg
  # run the exact-export test and fail on exactly those two names.
  any(grepl("gcov|__llvm_prof|asan|ubsan|tsan|msan|sancov", syms))
}

# Was this build link-time optimised? It matters for the assertions that a
# hidden function is present by name in zukomp.so: under LTO the linker sees
# the whole object, inlines a hidden function into its callers and drops
# its out-of-line copy, or drops it outright when nothing calls it, so the
# code is linked and its name is gone (the lto job and the gcc-asan leg,
# whose -flto=10 is the container's, both showed mz_version and the
# mz_zip_* names missing). The shared object keeps no mark of LTO, so this
# reads libzukomp.a, compiled with the same $(ALL_CFLAGS): under LTO its
# members are GCC's .gnu.lto_ sections or LLVM bitcode ("BC" 0xC0DE), the
# rule zuarrow's and zucsv's helper-abi.R use. With no archive to read, the
# answer is no, so the assertions run rather than skip.
is_lto_build <- function() {
  candidates <- c(
    if (nzchar(system.file("Meta", "package.rds", package = "zukomp"))) {
      arch <- .Platform$r_arch
      file.path(system.file(package = "zukomp"),
                if (nzchar(arch)) file.path("lib", arch) else "lib",
                "libzukomp.a")
    },
    test_path("..", "..", "src", "libzukomp.a")
  )
  candidates <- candidates[file.exists(candidates)]
  if (length(candidates) == 0L) {
    return(FALSE)
  }
  path <- candidates[[1L]]
  bytes <- readBin(path, "raw", file.size(path))
  length(grepRaw(".gnu.lto_", bytes, fixed = TRUE)) > 0L ||
    length(grepRaw(as.raw(c(0x42, 0x43, 0xc0, 0xde)), bytes, fixed = TRUE)) > 0L
}

# Text of the installed public header. Reading the *installed* copy, not the
# source tree, is the point: it is what a LinkingTo consumer actually sees.
#
# In an installed layout a missing header is the failure the header audits
# exist to report, so it fails here rather than skipping (#139). Only under
# load_all(), where system.file() reads the source tree's inst/, may it skip.
installed_header <- function(name = "zukomp.h") {
  if (nzchar(system.file("Meta", "package.rds", package = "zukomp"))) {
    path <- file.path(system.file(package = "zukomp"), "include", name)
    if (!file.exists(path)) {
      stop(name, " is missing from the installed package", call. = FALSE)
    }
  } else {
    path <- system.file("include", name, package = "zukomp")
    skip_if(!nzchar(path), paste0(name, " is not in the source tree"))
  }
  readLines(path, warn = FALSE)
}

# The same header with C comments removed. The hygiene rules are about what
# the header *declares*: a comment that says "no miniz type appears here" is
# fine and worth keeping, a declaration that mentions one is not.
installed_header_code <- function(name = "zukomp.h") {
  text <- paste(installed_header(name), collapse = "\n")
  text <- gsub("/\\*.*?\\*/", " ", text)   # block comments, non-greedy
  text <- gsub("//[^\n]*", " ", text)      # line comments
  strsplit(text, "\n", fixed = TRUE)[[1L]]
}

# Is this a real installed layout, or devtools::load_all()? Decided once,
# here, from a file that has nothing to do with the artifacts under test --
# so "there is nothing to test here" can never be confused with "the thing
# under test is missing". That distinction is the whole point: everything
# below is installed by src/install.libs.R, and asking system.file() for each
# artifact and skipping on the empty answer made these tests unable to report
# the only failure they exist to detect.
#
# Same reason as exported_symbols() above for living in a helper: a parallel
# worker sources helper-*.R, not another test file's file scope, so a copy at
# the top of test-linking.R is found in some shuffled orders and not others.
skip_if_not_installed_layout <- function() {
  # Meta/package.rds is written by R's install step and by nothing else. It
  # must be something outside inst/: under load_all() system.file() resolves
  # against the source tree's inst/, so anything installed *from* inst/ --
  # a header, say -- is found there too and would report an installed layout
  # that has no libs/ or lib/ in it.
  skip_if(!nzchar(system.file("Meta", "package.rds", package = "zukomp")),
          "not an installed layout")
}

# Absolute path to something install.libs.R is responsible for, without
# asking system.file() whether it exists -- the caller asserts that, and a
# missing file must fail rather than skip.
installed_path <- function(...) {
  skip_if_not_installed_layout()
  file.path(system.file(package = "zukomp"), ...)
}

# The architecture-specific directory holding the static archive. R_ARCH is
# empty on single-arch Unix, so this is plain "lib" there, and "/x64" on
# Windows, so "lib/x64"; on a multi-arch install each architecture gets its
# own, because the archive is arch-specific object code and the two must not
# overwrite each other.
installed_lib_dir <- function() {
  arch <- .Platform$r_arch
  installed_path(if (nzchar(arch)) file.path("lib", arch) else "lib")
}

# Symbols of the installed static archive, the LinkingTo surface. nm over an
# archive interleaves a "member.o:" line before each member's symbols; those
# are not symbols, so keep only lines carrying a symbol type.
archive_symbols <- function() {
  nm <- Sys.which("nm")
  skip_if(!nzchar(nm), "nm is not available on this platform")

  # Not a skip: by the time we are here the layout exists, so an absent
  # archive is a failure of the install, which is what this audits.
  archive <- file.path(installed_lib_dir(), "libzukomp.a")
  expect_true(file.exists(archive))

  out <- suppressWarnings(
    system2(nm, c("-g", shQuote(archive)), stdout = TRUE, stderr = FALSE)
  )
  syms <- grep("^[0-9a-fA-F ]*\\s[A-Za-z]\\s", out, value = TRUE)
  # Not a skip either: an archive with no members still exists and still has
  # a size, and skipping on empty nm output let every audit below report a
  # skip for it (#139). The positive control is a function the archive
  # exists to provide, so "no mz_zip_writer_" cannot pass on an empty table.
  if (!any(grepl("\\b_?mz_zip_reader_init_mem$", syms))) {
    stop("libzukomp.a lists no mz_zip_reader_init_mem: empty or unreadable ",
         "archive (", length(out), " lines from nm)", call. = FALSE)
  }
  syms
}

# Of those, the ones this archive defines rather than needs from elsewhere.
archive_defined <- function() {
  grep("\\sU\\s", archive_symbols(), value = TRUE, invert = TRUE)
}

# Of those, the ones this archive needs from elsewhere (libc), as bare names:
# no Mach-O or Windows leading underscores and no glibc version suffix.
# archive_symbols() has already insisted the table is not empty.
archive_undefined <- function() {
  syms <- grep("\\sU\\s", archive_symbols(), value = TRUE)
  syms <- sub("@.*$", "", sub("^.*[[:space:]]", "", syms))
  unique(sub("^_+", "", syms))
}

# Of the archive's defined names, those that carry none of the prefixes the
# archive allows (#173): zukompv_ for the renamed vendored zstd, lz4 and
# snappy, zu_ and zukomp_static_api for zukomp's own, zuar_ and zuarchive_
# for the archive layer's (#208, whose header zuarchive.h is installed), and
# miniz's own prefixes, since its header is the installed interface.
#
# Toolchains define names of their own beside the code's, and two kinds
# spell another symbol's name inside theirs. Those are read through to the
# name they carry, which must itself be allowed, so that an unprefixed
# vendored symbol fails the audit under any toolchain:
#
# - mingw-w64 GCC emits `.refptr.<name>`, a COMDAT pointer slot, for each
#   external symbol whose address a translation unit takes (seen on the
#   Windows legs: `.refptr.zukompv_HUF_compress1X_repeat`).
# - ASan on ELF emits `__odr_asan_gen_<name>`, an ODR indicator, per
#   instrumented global.
#
# And three names are the sanitizer's alone, matched exactly: ASan's ELF
# section bounds `__start_asan_globals` and `__stop_asan_globals`, and its
# Mach-O `___asan_globals_registered`. Names here have had one leading
# underscore removed (archive_defined_names()).
archive_unprefixed <- function(names) {
  carried <- sub("^\\.refptr\\.", "", names)
  carried <- sub("^_*odr_asan_gen_", "", carried)
  own <- c("_start_asan_globals", "_stop_asan_globals",
           "__asan_globals_registered")
  allowed <- "^(zukompv_|zu_|zukomp_static_api$|zuar_|zuarchive_|mz_|tdefl_|tinfl_|miniz_)"
  names[!(names %in% own) & !grepl(allowed, carried)]
}

# The names the archive defines, bare: no Mach-O or Windows leading
# underscore. Global ones only (nm -g), hidden or not -- hidden visibility
# keeps them out of a consumer's export table, not out of its link.
archive_defined_names <- function() {
  syms <- sub("^.*[[:space:]]", "", archive_defined())
  unique(sub("^_", "", syms))
}

# Every symbol, global or local, that libzukomp.a places in a writable
# section: .data, .bss, common, or thread-local storage (#173). Read from the
# section, not the nm letter, because a static in .bss is a local 'b' that
# nm -g never lists. The same audit as zuarrow's helper-abi.R makes of its
# own archive, which links this one.
archive_writable <- function() {
  nm <- Sys.which("nm")
  skip_if(!nzchar(nm), "nm is not available on this platform")
  archive <- file.path(installed_lib_dir(), "libzukomp.a")
  expect_true(file.exists(archive))
  run <- function(args) {
    suppressWarnings(system2(nm, c(args, shQuote(archive)), stdout = TRUE,
                             stderr = FALSE))
  }
  if (Sys.info()[["sysname"]] == "Darwin") {
    out <- run("-m")
    # The same positive control as archive_symbols(): an unreadable archive
    # must not pass as one with nothing writable in it.
    if (!any(grepl("_mz_zip_reader_init_mem$", out))) {
      stop("nm -m lists no mz_zip_reader_init_mem in libzukomp.a",
           call. = FALSE)
    }
    hits <- out[grepl("\\(__DATA,__(data|bss|common)\\)|\\(__DATA,__thread",
                      out)]
    names <- sub("^.*\\s", "", trimws(hits))
  } else {
    out <- run(c("-f", "sysv", "--defined-only"))
    if (!any(grepl("mz_zip_reader_init_mem", out))) {
      stop("nm -f sysv lists no mz_zip_reader_init_mem in libzukomp.a",
           call. = FALSE)
    }
    rows <- strsplit(out[grepl("\\|", out)], "\\|")
    rows <- rows[lengths(rows) >= 7L]
    section <- trimws(vapply(rows, `[[`, "", 7L))
    names <- trimws(vapply(rows, `[[`, "", 1L))
    writable <- grepl("^\\.(data|bss|tdata|tbss)", section) &
      !grepl("^\\.data\\.rel\\.ro", section)
    names <- names[writable | section %in% c("*COM*", "COMMON")]
  }
  # Assembler-local labels, COFF's per-section symbols (".data") and
  # instrumentation are not program state.
  names[!grepl(
    "^(\\.|L[0-9_.]|l_|ltmp|__odr_)|asan|ubsan|sancov|gcov|__llvm|__profc|__profd",
    names
  )]
}
