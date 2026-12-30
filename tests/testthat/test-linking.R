# The LinkingTo surface: libzukomp.a (<pkg>/lib${R_ARCH}) and miniz's header,
# for a consumer that has to read or write a ZIP container, and since #173
# zukomp's codecs behind zukomp_static_api(), for one that decodes with no R.
# See src/Makevars for why both are second compilations of the same sources.
#
# These read the *installed* package, which is what a consumer sees. Under
# devtools::load_all() there is no installed layout, so they skip; R CMD check
# runs them against a real installation, which is where they have teeth.
#
# "No layout" is decided once, by skip_if_not_installed_layout(), from a file
# R's own inst step installs -- never from the artifacts under test. An
# earlier version asked system.file() for each artifact and skipped on an
# empty answer, which made every test here unable to fail for the one thing
# it exists to detect: delete the archive from an installation and all five
# reported a skip, which R CMD check passes.
#
# installed_path(), installed_lib_dir(), archive_symbols() and
# archive_defined() are in helper-abi.R, not here: this suite runs in
# parallel, and a worker sources helper-*.R but not another test file's file
# scope.

test_that("the static archive and miniz.h are installed", {
  archive <- file.path(installed_lib_dir(), "libzukomp.a")
  expect_true(file.exists(archive))
  expect_gt(file.size(archive), 0)

  # The merge is the fragile part: install.libs.R writes miniz.h into
  # <pkg>/include during the libs step, and R's own "inst" step copies
  # zukomp.h there afterwards. If that replaced the directory instead of
  # merging into it, the archive would still install and only miniz.h would
  # vanish.
  expect_true(file.exists(installed_path("include", "miniz.h")))
  expect_true(file.exists(installed_path("include", "zukomp.h")))
  expect_true(file.exists(installed_path("include", "zukomp-r.h")))
})

test_that("miniz's licence travels with the code it covers", {
  # miniz.h carries no copyright line and no permission notice of its own --
  # they live in miniz.c and in the upstream LICENSE file, neither of which R
  # installs. An installed zukomp ships miniz's header and a compiled copy of
  # miniz in the archive, so the notice has to be installed beside them or
  # the MIT terms travel with nothing.
  licence <- installed_path("licenses", "miniz-LICENSE")
  expect_true(file.exists(licence))
  expect_match(paste(readLines(licence, warn = FALSE), collapse = " "),
               "Permission is hereby granted")
})

test_that("zstd's, lz4's and snappy's licences travel with the code", {
  # BSD's binary-redistribution clause wants the notice beside the compiled
  # code, and an installed zukomp is exactly that -- in libs/ and, since
  # #173, in lib/libzukomp.a too.
  for (lib in c("zstd", "lz4")) {
    licence <- installed_path("licenses", paste0(lib, "-LICENSE"))
    expect_true(file.exists(licence), info = lib)
    expect_match(paste(readLines(licence, warn = FALSE), collapse = " "),
                 "Redistribution and use in source and binary forms",
                 info = lib)
  }  # snappy's LICENSE is carquet's MIT notice; Google's BSD notice is in
  # COPYRIGHTS, which R installs from inst/.
  licence <- installed_path("licenses", "snappy-LICENSE")
  expect_true(file.exists(licence))
  expect_match(paste(readLines(licence, warn = FALSE), collapse = " "),
               "Permission is hereby granted")
  copyrights <- installed_path("COPYRIGHTS")
  expect_match(paste(readLines(copyrights, warn = FALSE), collapse = " "),
               "Copyright 2005 Google Inc", fixed = TRUE)
})

test_that("the archive defines the ZIP reader", {
  defined <- archive_defined()
  # The call sequence a consumer needs to pull one member out of an archive.
  required <- c("mz_zip_reader_init_file", "mz_zip_reader_locate_file_v2",
                "mz_zip_reader_file_stat", "mz_zip_reader_extract_iter_new",
                "mz_zip_reader_extract_iter_read",
                "mz_zip_reader_extract_iter_free", "mz_zip_reader_end")
  for (name in required) {
    expect_length(grep(paste0("\\b_?", name, "\\b"), defined, value = TRUE), 1L)
  }
})

test_that("the archive defines the ZIP writer", {
  # For zuarchive (#174): to memory and through a write callback, members
  # whole or through a read callback, then finalize and end.
  defined <- archive_defined()
  required <- c("mz_zip_writer_init_heap", "mz_zip_writer_init_v2",
                "mz_zip_writer_add_mem_ex_v2",
                "mz_zip_writer_add_read_buf_callback",
                "mz_zip_writer_finalize_archive",
                "mz_zip_writer_finalize_heap_archive", "mz_zip_writer_end")
  for (name in required) {
    expect_length(grep(paste0("\\b_?", name, "\\b"), defined, value = TRUE),
                  1L)
  }
})

test_that("the archive reads no clock and links no stdout, abort, exit or RNG", {
  # The archive is linked whole into a consumer's shared object, so what it
  # needs from libc is what that consumer's R CMD check reads: the same
  # banned set test-abi.R holds zukomp.so to, less file I/O, which the
  # reader's and writer's file entry points need (fopen, fwrite).
  #
  # And no clock and no time zone on the writing side: upstream's writer
  # calls time() for a member given no time and localtime() for one given
  # a time, and patch 0007 (MINIZ_NO_CLOCK) removes both, so the same
  # members give the same bytes whenever and wherever they are written.
  # mktime() stays: the reader converts m_time with it.
  syms <- archive_undefined()
  banned <- c("abort", "exit", "_exit", "printf", "fprintf", "vprintf",
              "vfprintf", "puts", "fputs", "putchar", "fputc",
              "stderr", "stdout", "stderrp", "stdoutp", "iob", "acrt_iob_func",
              "rand", "srand", "random", "srandom",
              "assert_rtn", "assert_fail", "assert", "wassert",
              "time", "time32", "time64", "localtime", "localtime_r",
              "localtime_s", "localtime32", "localtime64", "localtime64_s",
              "gmtime", "gmtime_r", "gettimeofday", "clock_gettime", "clock")
  expect_identical(intersect(syms, banned), character())
})

test_that("the archive exports no zlib-ABI name and no R symbol", {
  # Same reason as for the shared object in test-abi.R, and it matters more
  # here: this object is linked into someone else's binary, next to the zlib
  # the R process already has.
  defined <- archive_defined()
  banned <- c("compress", "compressBound", "uncompress",
              "deflate", "deflateInit", "inflate", "inflateInit",
              "crc32", "adler32")
  for (name in banned) {
    expect_length(grep(paste0("\\b_?", name, "\\b"), defined, value = TRUE), 0L)
  }
  # No R glue: the archive carries the codecs since #173, but not the R
  # side of zukomp, nor its registration entry point.
  expect_length(grep("\\b_?(R_init_|zukomp_get_api|komp_)", defined,
                     value = TRUE), 0L)
})

test_that("the archive defines the static table and nothing that needs R", {
  # The accessor zukomp.h declares for it (#173).
  expect_true("zukomp_static_api" %in% archive_defined_names())
  # Nothing in it may need R: a consumer links it into code that runs with no
  # R at all (zugodb's readers, qio's). R's API is Rf_*, R_* and the
  # SEXP-typed globals; none of them may be left for the link to supply.
  needed <- setdiff(archive_undefined(), archive_defined_names())
  expect_identical(grep("^(Rf_|R_|Rprintf|REprintf|SET_|LOGICAL|INTEGER|REAL|RAW|CHAR|STRING_ELT|VECTOR_ELT|XLENGTH|LENGTH|PROTECT|UNPROTECT)",
                        needed, value = TRUE),
                   character())
})

test_that("the archive's prefix audit sees through toolchain names", {
  # The audit below must not pass on a toolchain's spelling of an unprefixed
  # vendored name, nor fail on a toolchain's own names: so it is checked
  # here on names, not only on whatever this machine's compiler emitted.
  ok <- c("zukompv_ZSTD_compress", "zu_int_codec_identity", "mz_version",
          "zukomp_static_api",
          ".refptr.zu_int_codec_identity", ".refptr.zukompv_HUF_compress1X_repeat",
          "_odr_asan_gen_zu_int_codec_zstd", "__odr_asan_gen_zukompv_LZ4_compress",
          "_start_asan_globals", "_stop_asan_globals",
          "__asan_globals_registered")
  expect_identical(archive_unprefixed(ok), character())
  bad <- c("ZSTD_compress", ".refptr.ZSTD_compress",
           "_odr_asan_gen_LZ4_compress_default", "carquet_snappy_decompress",
           "start_asan_globals_x", "XXH64")
  expect_identical(archive_unprefixed(bad), bad)
})

test_that("every vendored symbol in the archive carries zukomp's prefix", {
  # The archive is linked into shared objects that may hold another zstd,
  # lz4 or snappy (qio vendors all three). Hidden visibility keeps the
  # archive's copies out of the consumer's exports; only a prefix keeps them
  # from meeting another copy inside the consumer's own link (#173).
  # zukompv_ is that prefix (src/archive/zu_archive.h). zu_ and
  # zukomp_static_api are zukomp's own, and zuar_ and zuarchive_ the archive
  # layer's (#208). miniz keeps mz_, tdefl_, tinfl_ and miniz_: its header
  # is installed, and consumers (zuxlsx, the archive layer) call it by name
  # and assert on those names.
  # archive_unprefixed() reads through the names toolchains generate for
  # other symbols (helper-abi.R).
  stray <- archive_unprefixed(archive_defined_names())
  expect_identical(
    stray, character(),
    info = paste("defined without a prefix; rerun tools/make-archive-names.sh",
                 "after re-vendoring:", paste(head(stray, 20), collapse = " "))
  )
  # And the renames took: zstd's, lz4's and snappy's entry points are there
  # under the prefix, so the allow-list above is not passing on an archive
  # that lost them.
  defined <- archive_defined_names()
  for (name in c("zukompv_ZSTD_decompressStream", "zukompv_ZSTD_isError",
                 "zukompv_LZ4F_decompress", "zukompv_LZ4_decompress_safe",
                 "zukompv_LZ4_XXH32", "zukompv_ZSTD_XXH64",
                 "zukompv_carquet_snappy_decompress")) {
    expect_true(name %in% defined, info = name)
  }
})

test_that("the archive holds no writable global", {
  # zukomp_static_api() is usable from any thread with no initialisation
  # because nothing in the archive can change: the registry is const and the
  # test seams are constants (#173). zuarrow's test-abi.R asserts the same
  # of its own archive, which links this one.
  skip_if(is_instrumented_build(), "sanitizer runtimes add writable state")
  expect_identical(archive_writable(), character())
})

test_that("the shared object and the archive stay different builds", {
  # Since #208 the two share miniz's ZIP layer and the archive layer's
  # objects (compiled once, src/Makevars), so the codecs are what still
  # differ: the archive's are a second compilation, with every vendored name
  # renamed zukompv_ and a const registry, and the shared object's are not.
  # If someone ever linked the archive's codec objects into zukomp.so, or
  # the other way round, this fails.
  # compiled_symbols(): the shared object exports no miniz at all since #34,
  # so only its full symbol table shows what is compiled in.
  expect_length(grep("zukompv_", compiled_symbols(), value = TRUE), 0L)
  expect_gt(length(grep("zukompv_", archive_defined(), value = TRUE)), 0L)
  expect_gt(length(grep("mz_zip_reader", archive_defined(), value = TRUE)), 0L)
  expect_gt(length(grep("mz_zip_reader", compiled_symbols(), value = TRUE)), 0L)
})
