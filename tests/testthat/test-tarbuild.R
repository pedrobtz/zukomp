# The tar builder of helper-tarbuild.R, which the hostile fixtures and the
# limit and truncation tests are made with, checked against the reference
# readers: what it writes is what utils::untar(), GNU tar and bsdtar read.

test_that("the builder's archives read in utils::untar(), GNU tar and bsdtar as built", {
  long <- strrep("long/", 25)
  bytes <- tar_build(
    tar_entry("ustar.txt", "ustar\n"),
    tar_entry("v7.txt", "v7\n", format = "v7"),
    tar_entry("name.txt", "prefixed\n", prefix = "pre"),
    tar_gnu_long(paste0(long, "gnu.txt")),
    tar_entry("ignored", "gnu\n", format = "gnu"),
    tar_pax(list(path = paste0(long, "pax.txt"))),
    tar_entry("ignored", "pax\n"),
    tar_entry("dir/", type = "5"),
    tar_entry("link", type = "2", link = "ustar.txt")
  )
  want <- list(
    "ustar.txt" = "ustar\n",
    "v7.txt" = "v7\n",
    "pre/name.txt" = "prefixed\n",
    "long/long/long/long/long/long/long/long/long/long/long/long/long/long/long/long/long/long/long/long/long/long/long/long/long/gnu.txt" = "gnu\n",
    "long/long/long/long/long/long/long/long/long/long/long/long/long/long/long/long/long/long/long/long/long/long/long/long/long/pax.txt" = "pax\n"
  )
  listed <- c(names(want), "dir/", "link")
  dir <- withr::local_tempdir()
  path <- file.path(dir, "b.tar")
  writeBin(bytes, path)
  expect_identical(untar_internal(path, list = TRUE), listed)
  ex <- file.path(dir, "untar")
  untar_internal(path, exdir = ex)
  for (name in names(want)) {
    expect_identical(rawToChar(read_bytes(file.path(ex, name))), want[[name]], info = name)
  }
  if (.Platform$OS.type != "windows") {
    # utils::untar() on Windows copies a link instead.
    expect_symlink(file.path(ex, "link"), "ustar.txt")
  }
  for (tool in c("gnutar", "bsdtar")) {
    exe <- system_tool(tool)
    expect_identical(system2(exe, c("-tf", shQuote(path)), stdout = TRUE), listed, info = tool)
  }
  # zuarchive reads the same.
  expect_identical(archive_list(archive_open(bytes))$name, listed)
})

test_that("the builder's checksum is the one the readers check", {
  h <- tar_header("a", size = 0)
  stored <- tar_layout(c(h, raw(1024)))$headers[[1]]
  expect_true(stored$checksum_ok)
  bad <- tar_header("a", set = list("148" = charToRaw("0000000")))
  expect_identical(bad, tar_checksum(bad))
  off <- tar_header("a", checksum = FALSE)
  expect_false(tar_layout(c(off, raw(1024)))$headers[[1]]$checksum_ok)
  expect_error(
    archive_list(archive_open(c(off, raw(1024)), format = "tar")),
    class = "zuarchive_error_malformed"
  )
})
