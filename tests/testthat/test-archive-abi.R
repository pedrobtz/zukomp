# The compiled code's binary surface: what zuarchive.so exports and links,
# checked by tools/check-symbols.sh, and the static link of miniz from
# zukomp's libzukomp.a (design D1, D5).

test_that("zuarchive.so exports R_init_zuarchive alone and links no forbidden symbol", {
  # tools/ is not installed, so this runs where the source tree is at hand:
  # devtools::test(), tools/ci-run-tests.R, and R CMD check through its
  # unpacked copy of the source package. CRAN machines are not CI's: skipped
  # there, with Windows, where R exports from a .def file.
  skip_on_cran()
  skip_on_os("windows")
  skip_if(!nzchar(Sys.which("nm")), "nm is not available")
  root <- source_root()
  skip_if(!nzchar(root), "no source tree beside the tests")
  script <- file.path(root, "tools", "check-symbols.sh")
  expect_true(file.exists(script))

  # zuarchive's own objects, where the build left them in the source tree.
  objects <- Sys.glob(file.path(root, "src", c("*.o", "core/*.o")))
  args <- c(
    script,
    if (is_instrumented_build()) "--instrumented",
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
      "int R_init_zuarchive(int n) { return printf(\"%d\\n\", n); }",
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
    c(file.path(root, "tools", "check-symbols.sh"), shQuote(so)),
    stdout = TRUE,
    stderr = TRUE
  ))
  expect_identical(attr(out, "status"), 1L)
  expect_true(any(grepl("exports more than R_init_zuarchive", out)))
  # gcc may turn printf() into puts() or putchar(); each is refused.
  expect_true(
    any(grepl("^(printf|puts|putchar)$", out)),
    info = paste(out, collapse = "\n")
  )
})

test_that("miniz is linked from libzukomp.a, at the version its header declares", {
  # mz_version() runs code from the archive; MZ_VERSION is the header the
  # glue was compiled against. A third witness is zukomp's installed
  # miniz.h, read as text.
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

test_that("miniz is linked into zuarchive.so, and a ZIP reads, with zukomp never loaded", {
  # design D5: no Imports. If libzukomp.a were not linked in, the call
  # below would fail to resolve mz_version (at link time on Linux and
  # Windows, at load or call time on macOS); if it resolved through zukomp,
  # zukomp would have to be loaded. Run in a fresh R so nothing else in the
  # suite has loaded zukomp first.
  skip_on_cran()
  # A fresh R loads the installed zuarchive, which is the code under test
  # only when this suite runs against an installed layout, not load_all().
  skip_if(
    !nzchar(system.file("Meta", "package.rds", package = "zuarchive")),
    "not an installed layout"
  )
  rscript <- file.path(R.home("bin"), "Rscript")
  script <- withr::local_tempfile(fileext = ".R")
  writeLines(
    c(
      "suppressMessages(library(zuarchive))",
      "v <- zuarchive:::miniz_version()",
      "z <- archive_open(system.file('extdata', 'hello.zip', package = 'zuarchive'))",
      "r <- rawToChar(archive_read(z, 'hello.txt'))",
      "cat(v[[1]], r, 'zukomp' %in% loadedNamespaces(), '\\n')"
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

test_that("miniz's symbols are inside zuarchive.so and none is exported", {
  skip_on_cran()
  skip_on_os("windows")
  nm <- Sys.which("nm")
  skip_if(!nzchar(nm), "nm is not available")
  syms <- system2(nm, shQuote(zuarchive_dll_path()), stdout = TRUE)
  # Defined, local or global: present in the object.
  expect_true(any(grepl("\\s[Tt]\\s_?mz_version$", syms)))
  # None global (T): hidden, so a consumer's miniz cannot bind to it.
  expect_false(any(grepl("\\sT\\s_?mz_", syms)))
})
