# The wording of every refusal, pinned (#58). The other files assert the
# classes, which are the contract; these snapshots catch a message that
# names the wrong thing, quotes badly, or is no longer reached because a
# later guard (in C, say) refuses first with the same class. Paths are
# relative to a temporary working directory, so the snapshots are the same
# on every platform.

test_that("abort_status() words every status for every format", {
  codes <- zuarchive:::zuarchive_codes()
  errors <- codes[startsWith(names(codes), "ZUAR_E_")]
  for (format in c("zip", "tar", "cfb")) {
    # Each status from a path with a member, then from memory without one:
    # the condition's classes and its message.
    out <- character()
    for (name in names(errors)) {
      for (args in list(
        list(path = "a.bin", member = "m/x.txt"),
        list(path = NA_character_, member = NULL)
      )) {
        err <- tryCatch(
          do.call(
            zuarchive:::abort_status,
            c(list(errors[[name]], format = format), args)
          ),
          error = identity
        )
        out <- c(
          out,
          sprintf("%s, %s:", name, if (is.na(args$path)) "memory" else "path"),
          paste0("  [", paste(class(err), collapse = " "), "]"),
          paste0("  ", conditionMessage(err))
        )
      }
    }
    expect_snapshot(cat(out, sep = "\n"))
  }
})

test_that("archive_open() and archive_limits() word their refusals", {
  withr::local_dir(withr::local_tempdir())
  dir.create("d")
  writeBin(charToRaw("not an archive at all, just text"), "t.bin")
  zip <- zip_of(list("a.txt" = charToRaw("a")))
  writeBin(zip, "a.zip")
  expect_snapshot(error = TRUE, transform = scrub_wd, {
    archive_open(1)
    archive_open(NA_character_)
    archive_open("")
    archive_open(c("a", "b"))
    archive_open("d")
    archive_open("nothing.zip")
    archive_open("t.bin")
    archive_open(charToRaw("not an archive at all, just text"))
    archive_open("a.zip", format = "rar")
    archive_open("a.zip", format = "tar")
    archive_open(zip, format = "cfb")
    archive_open(zip, limits = list())
    archive_limits(max_entries = 0)
    archive_limits(max_entries = NA)
    archive_limits(max_entries = Inf)
    archive_limits(max_member = -1)
    archive_limits(max_name = 2^53)
    archive_limits(max_total = "1")
    archive_limits(max_ratio = c(1, 2))
  })
})

test_that("the readers word their refusals, from a path and from memory", {
  cfb <- read_bytes(fixture("cfb-header.cfb"))
  withr::local_dir(withr::local_tempdir())
  zip <- zip_of(list(
    "a.txt" = charToRaw("a"),
    "nul.bin" = as.raw(c(0x61, 0x00)),
    "latin.bin" = as.raw(c(0x61, 0xe9))
  ))
  writeBin(zip, "a.zip")
  for (x in list("a.zip", zip)) {
    z <- archive_open(x)
    expect_snapshot(error = TRUE, transform = scrub_wd, {
      archive_list(1)
      archive_read(z, NA_character_)
      archive_read(z, c("a", "b"))
      archive_read(z, "")
      archive_read(z, "missing.txt")
      archive_read(z, "a.txt", as = "chars")
      archive_read(z, "nul.bin", as = "text")
      archive_read(z, "latin.bin", as = "text")
      archive_stream(z, "a.txt", callback = 1)
      archive_stream(z, "a.txt", function(b) NULL, chunk_size = 0)
      archive_stream(z, "a.txt", function(b) NULL, chunk_size = Inf)
      archive_stream(z, "a.txt", function(b) NULL, chunk_size = 1.5)
    })
  }
  expect_snapshot(error = TRUE, transform = scrub_wd, {
    archive_extract(cfb, "out")
  })
  z <- archive_open(zip)
  bad <- unserialize(serialize(z, NULL))
  expect_snapshot(error = TRUE, transform = scrub_wd, {
    archive_list(bad)
  })
})

test_that("archive_extract() words its refusals, from a path and from memory", {
  withr::local_dir(withr::local_tempdir())
  cases <- list(
    links = list(list("a.txt" = charToRaw("a")), list(links = NA)),
    missing = list(list("a.txt" = charToRaw("a")), list(members = "b.txt")),
    members = list(list("a.txt" = charToRaw("a")), list(members = NA_character_)),
    traversal = list(list("../a.txt" = charToRaw("a")), list()),
    absolute = list(list("/a.txt" = charToRaw("a")), list()),
    duplicate = list(list("a/./b.txt" = charToRaw("1"), "a/b.txt" = charToRaw("2")), list()),
    parent = list(list("a" = charToRaw("1"), "a/b.txt" = charToRaw("2")), list())
  )
  for (case in names(cases)) {
    bytes <- zip_of(cases[[case]][[1L]])
    file <- paste0(case, ".zip")
    writeBin(bytes, file)
    for (x in list(file, bytes)) {
      out <- paste0("out-", case, "-", is.raw(x))
      expect_snapshot(
        error = TRUE,
        transform = scrub_wd,
        do.call(archive_extract, c(list(x, out), cases[[case]][[2L]]))
      )
    }
  }
  writeBin(charToRaw("old"), "a.txt")
  expect_snapshot(error = TRUE, transform = scrub_wd, {
    archive_extract(zip_of(list("a.txt" = charToRaw("new"))), ".")
  })
  link <- tar_build(tar_entry("l", type = "2", link = "a.txt"))
  expect_snapshot(error = TRUE, transform = scrub_wd, {
    archive_extract(link, "out-link")
  })
})

test_that("archive_write() words its refusals", {
  withr::local_dir(withr::local_tempdir())
  writeLines("a", "a.txt")
  writeLines("b", "b.txt")
  dir.create("d")
  expect_snapshot(error = TRUE, transform = scrub_wd, {
    archive_write(NA_character_, "a.txt")
    archive_write(c("x", "y"), "a.txt")
    archive_write("d", "a.txt")
    archive_write("nowhere/out.zip", "a.txt")
    archive_write("out.zip", "a.txt", format = "rar")
    archive_write("out.zip", NA_character_)
    archive_write("out.zip", 1)
    archive_write("out.zip", "d")
    archive_write("out.zip", "missing.txt")
    archive_write("out.zip", c("a.txt", "b.txt"), names = "a")
    archive_write("out.zip", "a.txt", names = NA_character_)
    archive_write("out.zip", c("a.txt", "b.txt"), names = c("x", "x"))
    archive_write("out.zip", c("a.txt", "b.txt"), names = c("x", "x/y"))
    archive_write("out.zip", "a.txt", names = "../x")
    archive_write("out.zip", "a.txt", names = "/x")
    archive_write("out.zip", "a.txt", names = "x/")
    archive_write("out.zip", "a.txt", mtime = "now")
    archive_write("out.zip", "a.txt", mtime = 1)
    archive_write("out.zip", "a.txt", mtime = as.POSIXct(NA))
    archive_write("out.zip", "a.txt", mtime = as.POSIXct("1970-01-01", tz = "UTC"))
    archive_write("out.zip", "a.txt", mtime = as.POSIXct("2200-01-01", tz = "UTC"))
    archive_write("out.tar", "a.txt", format = "tar", mtime = as.POSIXct("1960-01-01", tz = "UTC"))
    archive_write("out.zip", "a.txt", compression = NA)
    archive_write("out.zip", "a.txt", compression = "lzma")
  })
})
