# The archive layer's binary surface (from zuarchive, #208): what zukomp.so
# exports and what the layer's objects link, checked by
# tools/zuar/check-symbols.sh; the miniz linked in (design D1, D5); and the
# layer's objects in libzukomp.a.

test_that("zukomp.so exports R_init_zukomp alone and the archive layer links no forbidden symbol", {
  # tools/ is not installed, so this runs where the source tree is at hand:
  # devtools::test(), tools/ci/run-tests.R, and R CMD check through its
  # unpacked copy of the source package. CRAN machines are not CI's: skipped
  # there, with Windows, where R exports from a .def file.
  skip_on_cran()
  skip_on_os("windows")
  skip_if(!nzchar(Sys.which("nm")), "nm is not available")
  root <- source_root()
  skip_if(!nzchar(root), "no source tree beside the tests")
  script <- file.path(root, "tools", "zuar", "check-symbols.sh")
  expect_true(file.exists(script))

  # The archive layer's own objects, where the build left them in the
  # source tree: its .Call glue and its core. zukomp's own are audited
  # through the shared object by test-abi.R.
  objects <- Sys.glob(file.path(root, "src", c("zuarchive.o", "zuar/*.o")))
  args <- c(
    script,
    if (zuar_is_instrumented_build()) "--instrumented",
    shQuote(zuarchive_dll_path()),
    shQuote(objects)
  )
  out <- suppressWarnings(system2("sh", args, stdout = TRUE, stderr = TRUE))
  status <- attr(out, "status")
  expect_null(status, info = paste(out, collapse = "\n"))
  # Something was checked: the shared object, or in an instrumented build
  # the objects (which R CMD check leaves in its unpacked source).
  expect_true(
    any(grepl("links no forbidden symbol", out)),
    info = paste(out, collapse = "\n")
  )
})

test_that("check-symbols.sh fails on a forbidden symbol and an extra export", {
  # The script's own test: a wrong script would turn every failure above
  # into a pass. Compiled here from a two-line C file.
  skip_on_cran()
  skip_on_os("windows")
  skip_if(!nzchar(Sys.which("nm")), "nm is not available")
  root <- source_root()
  skip_if(!nzchar(root), "no source tree beside the tests")
  cc <- strsplit(
    trimws(system2(
      file.path(R.home("bin"), "R"),
      c("CMD", "config", "CC"),
      stdout = TRUE
    )),
    " "
  )[[1]]
  skip_if(!nzchar(Sys.which(cc[[1]])), "no C compiler")
  dir <- withr::local_tempdir()
  writeLines(
    c(
      "#include <stdio.h>",
      "int R_init_zukomp(int n) { return printf(\"%d\\n\", n); }",
      "int extra_export(void) { return 1; }"
    ),
    file.path(dir, "bad.c")
  )
  so <- file.path(dir, "bad.so")
  built <- system2(
    cc[[1]],
    c(
      cc[-1],
      "-shared",
      "-fPIC",
      "-o",
      shQuote(so),
      shQuote(file.path(dir, "bad.c"))
    ),
    stdout = FALSE,
    stderr = FALSE
  )
  skip_if(built != 0L, "could not build the probe")
  out <- suppressWarnings(system2(
    "sh",
    c(file.path(root, "tools", "zuar", "check-symbols.sh"), shQuote(so)),
    stdout = TRUE,
    stderr = TRUE
  ))
  expect_identical(attr(out, "status"), 1L)
  expect_true(any(grepl("exports more than R_init_zukomp", out)))
  # gcc may turn printf() into puts() or putchar(); each is refused.
  expect_true(
    any(grepl("^(printf|puts|putchar)$", out)),
    info = paste(out, collapse = "\n")
  )
})

test_that("the miniz linked in is at the version its header declares", {
  # mz_version() runs the linked miniz (src/Makevars' miniz_zip.o, the
  # compilation libzukomp.a carries); MZ_VERSION is the header the glue was
  # compiled against. A third witness is zukomp's installed miniz.h, read as
  # text.
  versions <- miniz_version()
  expect_identical(versions[[1]], versions[[2]])
  header <- system.file("include", "miniz.h", package = "zukomp")
  skip_if(!nzchar(header), "zukomp's miniz.h is not installed")
  line <- grep("^#define MZ_VERSION ", readLines(header), value = TRUE)
  expect_identical(
    versions[[1]],
    sub('^#define MZ_VERSION "([^"]+)".*$', "\\1", line)
  )
})

test_that("miniz is linked into zukomp.so, and a ZIP reads, with zuarchive never loaded", {
  # Since #208 the archive layer is zukomp's own: a fresh R that loads
  # zukomp alone reads a ZIP, through the miniz linked into zukomp.so, and
  # never loads the zuarchive package it came from (which need not be
  # installed). If miniz were not linked in, the call below would fail to
  # resolve mz_version (at link time on Linux and Windows, at load or call
  # time on macOS). Run in a fresh R so nothing else in the suite has loaded
  # anything first.
  skip_on_cran()
  # A fresh R loads the installed zukomp, which is the code under test
  # only when this suite runs against an installed layout, not load_all().
  skip_if(
    !nzchar(system.file("Meta", "package.rds", package = "zukomp")),
    "not an installed layout"
  )
  rscript <- file.path(R.home("bin"), "Rscript")
  script <- withr::local_tempfile(fileext = ".R")
  writeLines(
    c(
      "suppressMessages(library(zukomp))",
      "v <- zukomp:::miniz_version()",
      "z <- archive_open(system.file('extdata', 'hello.zip', package = 'zukomp'))",
      "r <- rawToChar(archive_read(z, 'hello.txt'))",
      "cat(v[[1]], r, 'zuarchive' %in% loadedNamespaces(), '\\n')"
    ),
    script
  )
  libs <- paste(.libPaths(), collapse = .Platform$path.sep)
  out <- withr::with_envvar(
    c(R_LIBS = libs),
    system2(
      rscript,
      c("--vanilla", shQuote(script)),
      stdout = TRUE,
      stderr = TRUE
    )
  )
  expect_identical(
    trimws(out[length(out)]),
    paste(miniz_version()[[1]], "hello FALSE")
  )
})

test_that("miniz's symbols are inside zukomp.so and none is exported", {
  skip_on_cran()
  skip_on_os("windows")
  nm <- Sys.which("nm")
  skip_if(!nzchar(nm), "nm is not available")
  syms <- system2(nm, shQuote(zuarchive_dll_path()), stdout = TRUE)
  # None global (T): hidden, so a consumer's miniz cannot bind to it. This
  # holds whatever the build, so it comes before the skip below.
  expect_false(any(grepl("\\sT\\s_?mz_", syms)))
  # Defined, local or global: present in the object. Not under LTO, which
  # inlines mz_version() into its one caller and drops its name
  # (is_lto_build()); the test above still reads its value through
  # miniz_version().
  skip_if(is_lto_build(), "LTO build: hidden functions are inlined away")
  expect_true(any(grepl("\\s[Tt]\\s_?mz_version$", syms)))
})

# ---- The C interface (roadmap Stage 7) ----------------------------------

test_that("zuarchive.h compiles alone as C99 with -Wall -pedantic -Werror", {
  skip_on_cran()
  skip_if(!nzchar(Sys.which(r_cc()[[1]])), "no C compiler")
  include <- system.file("include", package = "zukomp")
  expect_true(file.exists(file.path(include, "zuarchive.h")))
  # Alone: only the header, nothing before it, and a use of each kind of
  # declaration, so an incomplete one fails here rather than in a consumer.
  out <- compile_probe(
    c(
      "#include <zuarchive.h>",
      "int main(void) {",
      "  zuar_archive *a = NULL;",
      "  zuar_archive_limits l;",
      "  zuar_archive_entry e;",
      "  const zuarchive_api_v1 *api = zuarchive_static_api();",
      "  l.struct_size = (uint32_t)sizeof l;",
      "  e.struct_size = (uint32_t)sizeof e;",
      "  (void)e;",
      "  if (api->limits_default(&l) != ZUAR_OK) return 1;",
      "  if (zuar_archive_open_mem(&a, NULL, 0, ZUAR_FORMAT_NONE, &l) == ZUAR_OK)",
      "    zuar_archive_close(&a);",
      "  return zuar_archive_format(a) == ZUAR_FORMAT_NONE ? 0 : 1;",
      "}"
    ),
    paste0("-I", shQuote(include))
  )
  expect_null(attr(out, "status"), info = paste(out, collapse = "\n"))
})

test_that("zuarchive-r.h compiles with R's headers, unused or used", {
  # Not -std=c99 -pedantic: R's own headers are not (R_ext/Complex.h has an
  # anonymous struct), so at R's own standard, with every warning an error.
  skip_on_cran()
  skip_on_os("windows")
  skip_if(!nzchar(Sys.which(r_cc()[[1]])), "no C compiler")
  include <- system.file("include", package = "zukomp")
  r_flags <- strsplit(trimws(system2(
    file.path(R.home("bin"), "R"),
    c("CMD", "config", "--cppflags"),
    stdout = TRUE
  )), " ")[[1]]
  flags <- c(paste0("-I", shQuote(include)), r_flags)
  # Included but not called: static inline, so no unused-function error.
  unused <- compile_probe(
    c("#include <zuarchive-r.h>", "int main(void) { return 0; }"),
    flags,
    strict = FALSE
  )
  expect_null(attr(unused, "status"), info = paste(unused, collapse = "\n"))
  used <- compile_probe(
    c(
      "#include <zuarchive-r.h>",
      "int main(void) { return zuarchive_api() == NULL; }"
    ),
    flags,
    strict = FALSE
  )
  expect_null(attr(used, "status"), info = paste(used, collapse = "\n"))
})

test_that("libzukomp.a is installed under lib${R_ARCH}, beside the archive layer's headers", {
  skip_if(
    !nzchar(system.file("Meta", "package.rds", package = "zukomp")),
    "not an installed layout"
  )
  arch <- .Platform$r_arch
  lib <- if (nzchar(arch)) file.path("lib", arch) else "lib"
  expect_true(nzchar(system.file(lib, "libzukomp.a", package = "zukomp")))
  expect_true(nzchar(system.file("include", "zuarchive.h", package = "zukomp")))
  expect_true(nzchar(system.file("include", "zuarchive-r.h", package = "zukomp")))
})

test_that("libzukomp.a's archive-layer members define only prefixed globals and need no R", {
  skip_on_cran()
  skip_on_os("windows")
  # Coverage and sanitizer runtimes define names of their own in every
  # object; the R CMD check legs and tools/check-linking.sh (every OS)
  # audit the plain build.
  skip_if(zuar_is_instrumented_build(), "instrumented build")
  skip_if(!nzchar(Sys.which("nm")), "nm is not available")
  root <- source_root()
  skip_if(!nzchar(root), "no source tree beside the tests")
  archive <- zuarchive_archive_path()
  # Not a skip: where the source tree is, the build made the archive.
  expect_true(nzchar(archive))
  out <- suppressWarnings(system2(
    "sh",
    c(file.path(root, "tools", "zuar", "check-symbols.sh"), "--archive",
      shQuote(archive), shQuote("^zuar_[a-z]+[.]o$")),
    stdout = TRUE,
    stderr = TRUE
  ))
  expect_null(attr(out, "status"), info = paste(out, collapse = "\n"))
  expect_true(any(grepl("carries the zuar_ or zuarchive_ prefix", out)),
              info = paste(out, collapse = "\n"))
})

test_that("check-symbols.sh's archive audit reads through toolchain names", {
  # The filter alone, on names: what a mingw-w64 or ASan build would show,
  # which this machine's compiler may never emit.
  skip_on_cran()
  root <- source_root()
  skip_if(!nzchar(root), "no source tree beside the tests")
  ok <- c("zuar_archive_open_mem", "zuarchive_static_api",
          ".refptr.zuar_zip_open", "_odr_asan_gen_zuar_cfb_open",
          "__odr_asan_gen_zuarchive_get_api", "_start_asan_globals",
          "_stop_asan_globals", "__asan_globals_registered")
  bad <- c("mz_version", ".refptr.mz_version", "_odr_asan_gen_cfb_open",
           "start_asan_globals_x", "zuarx", "ZUAR_open")
  filter <- function(eol) {
    input <- withr::local_tempfile()
    writeBin(charToRaw(paste0(c(ok, bad), eol, collapse = "")), input)
    out <- suppressWarnings(system2(
      "sh",
      c(file.path(root, "tools", "zuar", "check-symbols.sh"), "--unprefixed"),
      stdin = input,
      stdout = TRUE,
      stderr = TRUE
    ))
    sub("\r$", "", out)
  }
  expect_identical(filter("\n"), bad)
  # Lines written on Windows end in CRLF (writeLines() there did).
  expect_identical(filter("\r\n"), bad)
})

test_that("check-symbols.sh fails on an unprefixed or R-needing archive and a consumer's extra export", {
  skip_on_cran()
  skip_on_os("windows")
  skip_if(!nzchar(Sys.which("nm")), "nm is not available")
  root <- source_root()
  skip_if(!nzchar(root), "no source tree beside the tests")
  cc <- r_cc()
  skip_if(!nzchar(Sys.which(cc[[1]])), "no C compiler")
  ar <- Sys.which("ar")
  skip_if(!nzchar(ar), "ar is not available")
  dir <- withr::local_tempdir()
  writeLines(
    c(
      "extern void Rf_error(const char *, ...);",
      "int zuar_archive_open_mem(void) { return 0; }",
      "int stray_global(void) { Rf_error(\"x\"); return 1; }"
    ),
    file.path(dir, "bad.c")
  )
  obj <- file.path(dir, "bad.o")
  built <- system2(cc[[1]], c(cc[-1], "-c", "-o", shQuote(obj),
                              shQuote(file.path(dir, "bad.c"))),
                   stdout = FALSE, stderr = FALSE)
  skip_if(built != 0L, "could not build the probe")
  lib <- file.path(dir, "libbad.a")
  system2(ar, c("rcs", shQuote(lib), shQuote(obj)))
  script <- file.path(root, "tools", "zuar", "check-symbols.sh")
  out <- suppressWarnings(system2("sh", c(script, "--archive", shQuote(lib)),
                                  stdout = TRUE, stderr = TRUE))
  expect_identical(attr(out, "status"), 1L)
  expect_true(any(out == "stray_global"), info = paste(out, collapse = "\n"))
  expect_true(any(out == "Rf_error"), info = paste(out, collapse = "\n"))

  # A consumer's shared object that exports more than R_init_<package>.
  writeLines(
    c("int R_init_consumer(void) { return 0; }",
      "int zuar_leaked(void) { return 1; }"),
    file.path(dir, "consumer.c")
  )
  so <- file.path(dir, "consumer.so")
  built <- system2(cc[[1]], c(cc[-1], "-shared", "-fPIC", "-o", shQuote(so),
                              shQuote(file.path(dir, "consumer.c"))),
                   stdout = FALSE, stderr = FALSE)
  skip_if(built != 0L, "could not build the consumer probe")
  out <- suppressWarnings(system2(
    "sh", c(script, "--package", "consumer", shQuote(so)),
    stdout = TRUE, stderr = TRUE
  ))
  expect_identical(attr(out, "status"), 1L)
  expect_true(any(grepl("exports more than R_init_consumer", out)))
  expect_true(any(out == "zuar_leaked"), info = paste(out, collapse = "\n"))
})
