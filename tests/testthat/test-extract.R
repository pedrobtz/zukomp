# archive_extract() (roadmap Stage 3; design sections 5 and 6). The oracle
# for "nothing written outside exdir" is a listing of the directory around
# exdir before and after, and of the absolute places the corpus aims at;
# for what is written, the bytes the reference writers (the zip package,
# archive_write()) put in, read back from the files.

test_that("every traversal fixture is refused with _path, and nothing is written anywhere", {
  for (name in names(traversal_cases())) {
    refused <- traversal_cases()[[name]]
    if (!refused) {
      next
    }
    for (route in c("path", "raw", "handle")) {
      info <- paste(name, route)
      parent <- withr::local_tempdir()
      writeLines("sentinel", file.path(parent, "sentinel.txt"))
      exdir <- file.path(parent, "out")
      before <- tree(parent)
      x <- switch(
        route,
        path = traversal(name),
        raw = read_bytes(traversal(name)),
        handle = archive_open(traversal(name))
      )
      err <- expect_error(archive_extract(x, exdir), class = "zuarchive_error_path", info = info)
      # Refused before anything is written: not even exdir.
      expect_identical(tree(parent), before, info = info)
      expect_false(dir.exists(exdir), info = info)
      expect_false(file.exists(file.path(parent, "zuarchive-evil.txt")), info = info)
      expect_false(file.exists(file.path(dirname(parent), "zuarchive-evil.txt")), info = info)
      expect_false(file.exists("/tmp/zuarchive-evil.txt"), info = info)
      if (!identical(name, "nul-byte.zip")) {
        expect_identical(err$written, character(0), info = info)
      }
    }
  }
})

test_that("the traversal fixtures are refused at extraction, not at open: they list", {
  for (name in setdiff(names(traversal_cases()), "nul-byte.zip")) {
    listed <- archive_list(archive_open(traversal(name)))
    expect_identical(listed$name[[1]], "good.txt", info = name)
  }
  # The NUL byte is refused at open, as Stage 2's reader refuses it.
  expect_error(archive_list(archive_open(traversal("nul-byte.zip"))), class = "zuarchive_error_path")
})

test_that("each refusal names the member and why", {
  parent <- withr::local_tempdir()
  exdir <- file.path(parent, "out")
  why <- list(
    "dotdot.zip" = c("../zuarchive-evil.txt", "\"..\" component"),
    "dotdot-inner.zip" = c("a/../../zuarchive-evil.txt", "\"..\" component"),
    "absolute.zip" = c("/tmp/zuarchive-evil.txt", "absolute path"),
    "drive.zip" = c("C:/zuarchive-evil.txt", "colon"),
    "drive-relative.zip" = c("C:zuarchive-evil.txt", "colon"),
    "backslash.zip" = c("..\\zuarchive-evil.txt", "backslash"),
    "duplicate.zip" = c("a.txt", "both would be written"),
    "duplicate-clean.zip" = c("a//b.txt", "both would be written"),
    "file-dir.zip" = c("a", "as a directory"),
    "symlink.zip" = c("link", "symbolic link")
  )
  for (name in names(why)) {
    err <- expect_error(archive_extract(traversal(name), exdir), class = "zuarchive_error_path")
    expect_identical(err$member, why[[name]][[1]], info = name)
    expect_match(conditionMessage(err), why[[name]][[2]], fixed = TRUE, info = name)
  }
})

test_that("names Windows aliases are refused on Windows and written as named elsewhere", {
  # Both sides of the platform rule, on every platform, through the
  # sanitiser itself.
  for (windows in c(FALSE, TRUE)) {
    p <- clean_paths(c("aux.c", "a./b", "d/CON", "a /b", "com10", "console"), windows = windows)
    expect_identical(p$ok, c(!windows, !windows, !windows, !windows, TRUE, TRUE), info = windows)
  }
  # And the extraction on this platform.
  for (name in c("windows-device.zip", "windows-trailing.zip")) {
    exdir <- withr::local_tempdir()
    if (.Platform$OS.type == "windows") {
      expect_error(archive_extract(traversal(name), exdir), class = "zuarchive_error_path")
      expect_identical(tree(exdir), character(0))
    } else {
      written <- archive_extract(traversal(name), exdir)
      bad <- archive_list(archive_open(traversal(name)))$name[[2]]
      expect_identical(written, file.path(exdir, c("good.txt", bad)), info = name)
      expect_identical(
        read_bytes(file.path(exdir, bad)),
        charToRaw("zuarchive traversal fixture\n"),
        info = name
      )
    }
  }
})

test_that("the sanitiser's rules, row by row", {
  rows <- list(
    list("a.txt", "a.txt"), list("a/b/c", "a/b/c"), list("a//b", "a/b"),
    list("./a/./b/", "a/b"), list("dir/", "dir"), list("..a/b..", "..a/b.."),
    list("...", "..."), list("caf\u00e9/\u65e5", "caf\u00e9/\u65e5"),
    list("", NA), list("./", NA), list("/", NA), list("/etc", NA),
    list("..", NA), list("../a", NA), list("a/../b", NA), list("a/..", NA),
    list("C:/a", NA), list("C:a", NA), list("a:b", NA), list("a\\b", NA)
  )
  got <- clean_paths(vapply(rows, `[[`, "", 1), windows = FALSE)
  expect_identical(got$path, vapply(rows, function(r) as.character(r[[2]]), ""))
  expect_identical(got$ok, !is.na(got$path))
  expect_true(all(nzchar(got$reason[!got$ok])))
})

test_that("an archive from the zip package extracts to the bytes it was made from", {
  skip_if_not_installed("zip")
  src <- withr::local_tempdir()
  dir.create(file.path(src, "d", "e"), recursive = TRUE)
  files <- list(
    "top.txt" = charToRaw("top\n"),
    "d/mid.bin" = as.raw(0:255),
    "d/e/deep.txt" = charToRaw(strrep("deep ", 1000)),
    "d/e/empty" = raw(0)
  )
  for (n in names(files)) {
    writeBin(files[[n]], file.path(src, n))
  }
  zipfile <- file.path(withr::local_tempdir(), "ref.zip")
  withr::with_dir(src, zip::zip(zipfile, names(files), mode = "mirror"))
  exdir <- withr::local_tempdir()
  written <- archive_extract(zipfile, exdir)
  listed <- archive_list(archive_open(zipfile))$name
  expect_identical(written, file.path(exdir, sub("/$", "", listed)))
  for (n in names(files)) {
    expect_identical(read_bytes(file.path(exdir, n)), files[[n]], info = n)
  }
})

test_that("archive_write() then archive_extract() gives back every member", {
  corpus <- write_corpus()
  dir <- withr::local_tempdir()
  files <- member_files(dir, corpus)
  out <- file.path(dir, "rt.zip")
  archive_write(out, files, names = names(corpus))
  exdir <- file.path(dir, "out", "nested") # created, parents too
  written <- archive_extract(out, exdir)
  expect_identical(written, file.path(exdir, names(corpus)))
  for (i in seq_along(corpus)) {
    expect_identical(read_bytes(written[[i]]), corpus[[i]], info = names(corpus)[[i]])
  }
})

test_that("non-ASCII names land at the same paths under LC_ALL=C", {
  dir <- withr::local_tempdir()
  bytes <- zip_of(setNames(list(charToRaw("e\n"), charToRaw("j\n")), c("caf\u00e9.txt", "\u65e5/\u672c.txt")))
  exdir <- file.path(dir, "out")
  local({
    withr::local_locale(c(LC_CTYPE = "C", LC_COLLATE = "C"))
    archive_extract(bytes, exdir)
  })
  expect_identical(read_bytes(file.path(exdir, "caf\u00e9.txt")), charToRaw("e\n"))
  expect_identical(read_bytes(file.path(exdir, "\u65e5", "\u672c.txt")), charToRaw("j\n"))
})

test_that("directory members are created, and returned", {
  bytes <- zip_build(list(
    zip_member("d/"),
    zip_member("d/sub/"),
    zip_member("d/f.txt", charToRaw("f"))
  ))
  exdir <- withr::local_tempdir()
  written <- archive_extract(bytes, exdir)
  expect_identical(written, file.path(exdir, c("d", "d/sub", "d/f.txt")))
  expect_true(dir.exists(file.path(exdir, "d", "sub")))
  expect_identical(read_bytes(file.path(exdir, "d", "f.txt")), charToRaw("f"))
})

test_that("members selects members by name, in the archive's order", {
  bytes <- zip_of(list(a = charToRaw("A"), b = charToRaw("B"), c = charToRaw("C")))
  exdir <- withr::local_tempdir()
  written <- archive_extract(bytes, exdir, members = c("c", "a"))
  expect_identical(written, file.path(exdir, c("a", "c")))
  expect_identical(tree(exdir), c("a", "c"))
  expect_identical(archive_extract(bytes, withr::local_tempdir(), members = character(0)), character(0))

  # A bad member that is not selected does not stop the good ones.
  exdir <- withr::local_tempdir()
  expect_identical(
    archive_extract(traversal("dotdot.zip"), exdir, members = "good.txt"),
    file.path(exdir, "good.txt")
  )
})

test_that("nothing is overwritten: an existing file, and a link in the way, are refused", {
  bytes <- zip_of(list("a.txt" = charToRaw("new"), "d/b.txt" = charToRaw("new")))
  exdir <- withr::local_tempdir()
  writeBin(charToRaw("old"), file.path(exdir, "a.txt"))
  err <- expect_error(archive_extract(bytes, exdir), class = "zuarchive_error_path")
  expect_identical(err$member, "a.txt")
  expect_identical(err$written, character(0))
  expect_identical(read_bytes(file.path(exdir, "a.txt")), charToRaw("old"))

  skip_on_os("windows")
  # A symbolic link among the directories, pointing out of exdir: not
  # followed, so nothing lands where it points.
  outside <- withr::local_tempdir()
  exdir <- withr::local_tempdir()
  file.symlink(outside, file.path(exdir, "d"))
  err <- expect_error(
    archive_extract(bytes, exdir, members = "d/b.txt"),
    class = "zuarchive_error_path"
  )
  expect_identical(err$member, "d/b.txt")
  expect_identical(tree(outside), character(0))
  # A link where the file goes.
  exdir <- withr::local_tempdir()
  file.symlink(file.path(outside, "target"), file.path(exdir, "a.txt"))
  expect_error(archive_extract(bytes, exdir, members = "a.txt"), class = "zuarchive_error_path")
  expect_identical(tree(outside), character(0))
})

test_that("two names one file system folds together are refused, not overwritten", {
  bytes <- zip_of(list("A.txt" = charToRaw("upper"), "a.txt" = charToRaw("lower")))
  exdir <- withr::local_tempdir()
  if (case_insensitive(exdir)) {
    err <- expect_error(archive_extract(bytes, exdir), class = "zuarchive_error_path")
    expect_identical(err$member, "a.txt")
    expect_identical(err$written, file.path(exdir, "A.txt"))
    expect_identical(read_bytes(file.path(exdir, "A.txt")), charToRaw("upper"))
  } else {
    archive_extract(bytes, exdir)
    expect_identical(read_bytes(file.path(exdir, "a.txt")), charToRaw("lower"))
    expect_identical(read_bytes(file.path(exdir, "A.txt")), charToRaw("upper"))
  }
})

test_that("a member corrupt part-way stops the extraction: its file removed, the earlier ones kept", {
  members <- list(
    zip_member("first.txt", charToRaw("first\n")),
    zip_member("bad.txt", charToRaw("this member's CRC-32 will not match\n"))
  )
  members[[2]]$payload[1] <- xor(members[[2]]$payload[1], as.raw(1))
  bytes <- zip_build(c(members, list(zip_member("last.txt", charToRaw("last\n")))))
  exdir <- withr::local_tempdir()
  err <- expect_error(archive_extract(bytes, exdir), class = "zuarchive_error_crc")
  expect_identical(err$member, "bad.txt")
  expect_identical(err$written, file.path(exdir, "first.txt"))
  expect_identical(tree(exdir), "first.txt")

  # A DEFLATE stream cut short: _malformed, the same way.
  exdir <- withr::local_tempdir()
  err <- expect_error(
    archive_extract(test_path("fixtures", "hostile", "truncated-deflate.zip"), exdir),
    class = "zuarchive_error_malformed"
  )
  expect_identical(err$written, character(0))
  expect_identical(tree(exdir), character(0))
})

test_that("every member is checked before anything is written", {
  cases <- list(
    encrypted = list(zip_member("e.txt", charToRaw("secret"), flags = 1), "encrypted"),
    zstd = list(zip_member("z.bin", charToRaw("zstd"), method = 93), "format")
  )
  for (case in names(cases)) {
    bytes <- zip_build(list(zip_member("ok.txt", charToRaw("ok")), cases[[case]][[1]]))
    exdir <- withr::local_tempdir()
    err <- expect_error(
      archive_extract(bytes, exdir),
      class = paste0("zuarchive_error_", cases[[case]][[2]]),
      info = case
    )
    expect_identical(err$written, character(0), info = case)
    expect_identical(tree(exdir), character(0), info = case)
  }
  # A limit, the same way: max_member under the second member's size.
  bytes <- zip_of(list(small = charToRaw("s"), large = as.raw(rep(1, 100))))
  exdir <- withr::local_tempdir()
  z <- archive_open(bytes, limits = archive_limits(max_member = 99))
  err <- expect_error(archive_extract(z, exdir), class = "zuarchive_error_limit")
  expect_identical(err$limit, "max_member")
  expect_identical(tree(exdir), character(0))
})

test_that("archive_extract() refuses its arguments with their classes", {
  bytes <- zip_of(list(a = charToRaw("A")))
  dir <- withr::local_tempdir()
  exdir <- file.path(dir, "out")
  # x, as archive_open() refuses it, and a handle that is not ZIP.
  expect_error(archive_extract(1, exdir), class = "zuarchive_error_path")
  expect_error(archive_extract(NA_character_, exdir), class = "zuarchive_error_path")
  expect_error(archive_extract(file.path(dir, "missing.zip"), exdir), class = "zuarchive_error_not_found")
  expect_error(archive_extract(charToRaw("not a zip"), exdir), class = "zuarchive_error_format")
  expect_error(
    archive_extract(archive_open(fixture("tar-ustar.tar")), exdir),
    class = "zuarchive_error_format"
  )
  z <- archive_open(bytes)
  handle_release(z)
  expect_error(archive_extract(z, exdir), class = "zuarchive_error")
  # exdir
  for (bad in list(NA_character_, "", c(exdir, exdir), 1, NULL, character(0))) {
    expect_error(archive_extract(bytes, bad), class = "zuarchive_error_path")
  }
  file <- file.path(dir, "file")
  writeLines("x", file)
  expect_error(archive_extract(bytes, file), class = "zuarchive_error_path")
  # members
  for (bad in list(NA_character_, c("a", NA), "", 1, factor("a"), list("a"))) {
    expect_error(archive_extract(bytes, exdir, members = bad), class = "zuarchive_error_path")
  }
  err <- expect_error(archive_extract(bytes, exdir, members = c("a", "a")), class = "zuarchive_error_path")
  expect_identical(err$member, "a")
  err <- expect_error(archive_extract(bytes, exdir, members = "nope"), class = "zuarchive_error_not_found")
  expect_identical(err$member, "nope")
  # None of it wrote anything.
  expect_false(dir.exists(exdir))
})

test_that("exdir is created, and the paths are returned invisibly", {
  bytes <- zip_of(list(a = charToRaw("A")))
  exdir <- file.path(withr::local_tempdir(), "x", "y")
  expect_invisible(archive_extract(bytes, exdir))
  expect_identical(read_bytes(file.path(exdir, "a")), charToRaw("A"))
})
