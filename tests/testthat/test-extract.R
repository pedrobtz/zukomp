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

  # A symbolic link among the directories, pointing out of exdir: not
  # followed, so nothing lands where it points. On Windows a junction
  # stands in where the process may not make a symbolic link (#47).
  outside <- withr::local_tempdir()
  exdir <- withr::local_tempdir()
  link <- file.path(exdir, "d")
  remove_links_on_exit(link)
  made <- suppressWarnings(file.symlink(outside, link))
  if (!made && .Platform$OS.type == "windows") {
    made <- Sys.junction(outside, link)
  }
  expect_true(made)
  err <- expect_error(
    archive_extract(bytes, exdir, members = "d/b.txt"),
    class = "zuarchive_error_path"
  )
  expect_identical(err$member, "d/b.txt")
  expect_identical(tree(outside), character(0))
  # A link where the file goes.
  skip_if_not(can_symlink(), "this process cannot make symbolic links")
  exdir <- withr::local_tempdir()
  file.symlink(file.path(outside, "target"), file.path(exdir, "a.txt"))
  expect_error(archive_extract(bytes, exdir, members = "a.txt"), class = "zuarchive_error_path")
  expect_identical(tree(outside), character(0))
})

test_that("links meeting through a folded name never put a file outside exdir (#47)", {
  # a/b/c/x is a link to a/y, legal. A/B/C/X/l2 is judged by its letters:
  # four down, four up, so inside. Where the file system folds case,
  # A/B/C/X is the link x, and ../../../../t from a/y is two levels above
  # exdir. The link must be refused there, and is harmless elsewhere.
  skip_if_not(can_symlink(), "this process cannot make symbolic links")
  bytes <- tar_build(
    tar_entry("a/", type = "5"),
    tar_entry("a/b/", type = "5"),
    tar_entry("a/b/c/", type = "5"),
    tar_entry("a/y/", type = "5"),
    tar_entry("a/b/c/x", type = "2", link = "../../y"),
    tar_entry("A/B/C/X/l2", type = "2", link = "../../../../t"),
    tar_entry("A/B/C/X/L2/evil", charToRaw("escaped"))
  )
  parent <- withr::local_tempdir()
  dir.create(file.path(parent, "t"))
  exdir <- file.path(parent, "w", "out")
  remove_links_on_exit(file.path(exdir, c("a/b/c/x", "A/B/C/X/l2")))
  got <- tryCatch(archive_extract(bytes, exdir, links = TRUE), error = identity)
  if (inherits(got, "error")) {
    expect_s3_class(got, "zuarchive_error_path")
  }
  expect_identical(tree(file.path(parent, "t")), character(0))
  outside <- setdiff(
    list.files(parent, recursive = TRUE, all.files = TRUE, include.dirs = TRUE),
    c("t", "w", "w/out")
  )
  expect_true(all(startsWith(outside, "w/out/")), info = paste(outside, collapse = " "))
  if (case_insensitive(parent)) {
    expect_s3_class(got, "zuarchive_error_path")
  }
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
    bzip2 = list(zip_member("z.bin", charToRaw("bzip2"), method = 12), "format")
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
  # x, as archive_open() refuses it, and a handle extraction does not take
  # (a Compound File: design section 5).
  expect_error(archive_extract(1, exdir), class = "zuarchive_error_path")
  expect_error(archive_extract(NA_character_, exdir), class = "zuarchive_error_path")
  expect_error(archive_extract(file.path(dir, "missing.zip"), exdir), class = "zuarchive_error_not_found")
  expect_error(archive_extract(charToRaw("not a zip"), exdir), class = "zuarchive_error_format")
  expect_error(
    archive_extract(archive_open(fixture("cfb/v3-tree.cfb")), exdir),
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
  # links: TRUE or FALSE only.
  for (bad in list(NA, NULL, "TRUE", 1, c(TRUE, TRUE), logical(0))) {
    expect_error(archive_extract(bytes, exdir, links = bad), class = "zuarchive_error_path")
  }
  # None of it wrote anything.
  expect_false(dir.exists(exdir))
})

test_that("exdir is created, and the paths are returned invisibly", {
  bytes <- zip_of(list(a = charToRaw("A")))
  exdir <- file.path(withr::local_tempdir(), "x", "y")
  expect_invisible(archive_extract(bytes, exdir))
  expect_identical(read_bytes(file.path(exdir, "a")), charToRaw("A"))
})

test_that("links = FALSE refuses every link member, ZIP and tar, before writing anything", {
  zip <- zip_build(list(zip_member("a.txt", charToRaw("a")), zip_symlink("l", "a.txt")))
  tar <- tar_build(tar_entry("a.txt", "a"), tar_entry("l", type = "2", link = "a.txt"))
  hard <- tar_build(tar_entry("a.txt", "a"), tar_entry("l", type = "1", link = "a.txt"))
  for (x in list(zip, tar, hard)) {
    parent <- withr::local_tempdir()
    err <- expect_error(archive_extract(x, file.path(parent, "out")), class = "zuarchive_error_path")
    expect_identical(err$member, "l")
    expect_match(conditionMessage(err), "`links` is FALSE", fixed = TRUE)
    expect_identical(list.files(parent, all.files = TRUE, recursive = TRUE), character(0))
  }
})

test_that("links = TRUE writes a symbolic link whose target stays inside exdir, ZIP and tar alike", {
  zip <- zip_build(list(
    zip_member("d/f.txt", charToRaw("file")),
    zip_member("top.txt", charToRaw("top")),
    zip_symlink("d/l", "f.txt"),
    zip_symlink("d/up", "../top.txt"),
    zip_symlink("dl", "d")
  ))
  tar <- tar_build(
    tar_entry("d/f.txt", "file"),
    tar_entry("top.txt", "top"),
    tar_entry("d/l", type = "2", link = "f.txt"),
    tar_entry("d/up", type = "2", link = "../top.txt"),
    tar_entry("dl", type = "2", link = "d")
  )
  # Which branch this machine takes is found by R's own file.symlink(),
  # not by zuarchive: with the privilege, working links; without it
  # (Windows only), _path naming the first link member.
  privileged <- can_symlink()
  for (x in list(zip = zip, tar = tar)) {
    parent <- withr::local_tempdir()
    ex <- file.path(parent, "out")
    if (!privileged) {
      err <- expect_error(archive_extract(x, ex, links = TRUE), class = "zuarchive_error_path")
      expect_identical(err$member, "d/l")
      expect_match(conditionMessage(err), "SeCreateSymbolicLinkPrivilege", fixed = TRUE)
      next
    }
    remove_links_on_exit(file.path(ex, c("dl", "d/l", "d/up")))
    written <- archive_extract(x, ex, links = TRUE)
    expect_setequal(written, file.path(ex, c("d/f.txt", "top.txt", "d/l", "d/up", "dl")))
    expect_symlink(file.path(ex, "d/l"), "f.txt")
    expect_symlink(file.path(ex, "d/up"), "../top.txt")
    expect_symlink(file.path(ex, "dl"), "d")
    # The links lead where they say, inside exdir.
    for (case in list(c("d/l", "file"), c("d/up", "top"), c("dl/f.txt", "file"))) {
      p <- file.path(ex, case[[1]])
      expect_identical(
        read_bytes(p),
        charToRaw(case[[2]]),
        info = sprintf("%s: file.size() %s", case[[1]], format(file.size(p)))
      )
    }
  }
})

test_that("links = TRUE still refuses a target out of exdir, absolute, or through another link", {
  cases <- list(
    out = tar_build(tar_entry("l", type = "2", link = "../zuarchive-evil.txt")),
    deep = tar_build(tar_entry("a/l", type = "2", link = "../../zuarchive-evil.txt")),
    self = tar_build(tar_entry("a/l", type = "2", link = "..")),
    absolute = tar_build(tar_entry("l", type = "2", link = "/etc/passwd")),
    drive = tar_build(tar_entry("l", type = "2", link = "C:/Windows")),
    backslash = tar_build(tar_entry("l", type = "2", link = "..\\x")),
    inner = tar_build(tar_entry("a/l", type = "2", link = "b/../../x")),
    empty = tar_build(tar_entry("l", type = "2", link = "")),
    zip = zip_build(list(zip_symlink("l", "../zuarchive-evil.txt"))),
    # A file written through a link member: "dl" is a link, then
    # "dl/x.txt" is a file inside it.
    through = tar_build(tar_entry("dl", type = "2", link = "d"), tar_entry("dl/x.txt", "x")),
    hard_out = tar_build(tar_entry("h", type = "1", link = "../zuarchive-evil.txt")),
    hard_absent = tar_build(tar_entry("h", type = "1", link = "nowhere.txt")),
    hard_later = tar_build(tar_entry("h", type = "1", link = "a.txt"), tar_entry("a.txt", "a")),
    hard_dir = tar_build(tar_entry("d/", type = "5"), tar_entry("h", type = "1", link = "d/"))
  )
  for (name in names(cases)) {
    parent <- withr::local_tempdir()
    err <- expect_error(
      archive_extract(cases[[name]], file.path(parent, "out"), links = TRUE),
      class = "zuarchive_error_path",
      info = name
    )
    expect_false(is.null(err$member), info = name)
    expect_identical(list.files(parent, all.files = TRUE, recursive = TRUE), character(0), info = name)
    expect_false(file.exists(file.path(dirname(parent), "zuarchive-evil.txt")))
  }
})

test_that("a hard link is extracted as a copy of the earlier member's bytes", {
  x <- tar_build(
    tar_entry("a.txt", "shared bytes"),
    tar_entry("sub/h.txt", type = "1", link = "a.txt"),
    tar_entry("h2", type = "1", link = "sub/h.txt")
  )
  ex <- file.path(withr::local_tempdir(), "out")
  archive_extract(x, ex, links = TRUE)
  for (name in c("sub/h.txt", "h2")) {
    expect_identical(read_bytes(file.path(ex, name)), charToRaw("shared bytes"), info = name)
    expect_identical(Sys.readlink(file.path(ex, name)), "", info = name)
  }
  # A copy: changing one leaves the other as it was.
  writeBin(charToRaw("changed"), file.path(ex, "a.txt"))
  expect_identical(read_bytes(file.path(ex, "sub/h.txt")), charToRaw("shared bytes"))
  # Its target must be extracted too: selecting the link alone is refused.
  err <- expect_error(
    archive_extract(x, file.path(withr::local_tempdir(), "o"), members = "sub/h.txt", links = TRUE),
    class = "zuarchive_error_path"
  )
  expect_identical(err$member, "sub/h.txt")
})

test_that("a symbolic link the process may not create is _path, naming the member and the privilege", {
  x <- tar_build(tar_entry("a.txt", "a"), tar_entry("l", type = "2", link = "a.txt"))
  err <- expect_error(
    abort_status(zuarchive:::zuarchive_code("ZUAR_E_PRIVILEGE"), member = "l", format = "tar"),
    class = "zuarchive_error_path"
  )
  expect_identical(err$member, "l")
  expect_match(conditionMessage(err), "SeCreateSymbolicLinkPrivilege", fixed = TRUE)
  # The branch this machine takes, found by R's own file.symlink(): a
  # working link with the privilege, the refusal without it.
  privileged <- can_symlink()
  ex <- file.path(withr::local_tempdir(), "out")
  if (privileged) {
    remove_links_on_exit(file.path(ex, "l"))
    archive_extract(x, ex, links = TRUE)
    expect_symlink(file.path(ex, "l"), "a.txt")
    expect_identical(read_bytes(file.path(ex, "l")), charToRaw("a"))
  } else {
    err <- expect_error(archive_extract(x, ex, links = TRUE), class = "zuarchive_error_path")
    expect_identical(err$member, "l")
    expect_match(conditionMessage(err), "SeCreateSymbolicLinkPrivilege", fixed = TRUE)
  }
  # On Windows, say in the log which branch ran (both were asserted).
  if (.Platform$OS.type == "windows") {
    skip(paste(
      "record only: this Windows process",
      if (privileged) "holds" else "lacks",
      "the symbolic link privilege; that branch was checked"
    ))
  }
})

test_that("resolve_links() resolves targets from the member's directory, row by row", {
  rows <- list(
    list("l", "a.txt", "a.txt"),
    list("d/l", "f", "d/f"),
    list("d/l", "../f", "f"),
    list("d/e/l", "../../f", "f"),
    list("d/l", "./f", "d/f"),
    list("d/l", "e//f", "d/e/f"),
    list("d/l", "e/", "d/e"),
    list("l", "../f", NA),
    list("d/l", "..", NA),
    list("l", ".", NA),
    list("d/l", "e/../f", NA),
    list("l", "/f", NA),
    list("l", "C:f", NA),
    list("l", "a\\b", NA),
    list("l", "", NA)
  )
  got <- zuarchive:::resolve_links(
    vapply(rows, `[[`, "", 1),
    vapply(rows, `[[`, "", 2),
    windows = FALSE
  )
  want <- vapply(rows, function(r) as.character(r[[3]]), "")
  expect_identical(got$ok, !is.na(want))
  expect_identical(got$resolved[!is.na(want)], want[!is.na(want)])
  expect_true(all(nzchar(got$reason[is.na(want)])))
  # Windows's reserved names are refused there only.
  expect_true(zuarchive:::resolve_links("l", "aux", windows = FALSE)$ok)
  expect_false(zuarchive:::resolve_links("l", "aux", windows = TRUE)$ok)
})

test_that("a device or FIFO member is _format, and a broken ZIP link target refuses before writing", {
  # The first half of Go's hdr-only.tar: a FIFO and two devices among
  # ordinary members.
  half <- read_bytes(gotar_dir("hdr-only.tar"))[1:4608]
  parent <- withr::local_tempdir()
  err <- expect_error(
    archive_extract(half, file.path(parent, "out"), links = TRUE),
    class = "zuarchive_error_format"
  )
  expect_identical(err$member, "fifo")
  expect_identical(err$written, character(0))
  expect_identical(list.files(parent, all.files = TRUE, recursive = TRUE), character(0))
  # A ZIP symbolic link whose stored bytes fail their CRC-32: the target
  # is read as any member is, and its refusal stops the extraction.
  bad <- zip_symlink("l", "a.txt")
  bad$crc <- (bad$crc + 1) %% 2^32
  x <- zip_build(list(zip_member("a.txt", charToRaw("a")), bad))
  err <- expect_error(
    archive_extract(x, file.path(parent, "out"), links = TRUE),
    class = "zuarchive_error_crc"
  )
  expect_identical(err$member, "l")
  expect_identical(err$written, character(0))
  expect_identical(list.files(parent, all.files = TRUE, recursive = TRUE), character(0))
})

test_that("a symbolic link to its own directory is written as \".\" (#52)", {
  # zuar_link_resolve() accepted "." from a member below the root but gave
  # an empty plain form, which C then refused as ZUAR_E_ARG: an unclassed
  # "internal error". bsdtar and GNU tar write such a link as ".".
  for (dot in c(".", "./", "././/")) {
    got <- zuarchive:::resolve_links("d/l", dot, windows = FALSE)
    expect_true(got$ok, info = dot)
    expect_identical(got$target, ".", info = dot)
    expect_identical(got$resolved, "d", info = dot)
    x <- list(
      tar = tar_build(
        tar_entry("d/", type = "5"),
        tar_entry("d/f", "file"),
        tar_entry("d/l", type = "2", link = dot)
      ),
      zip = zip_build(list(zip_member("d/f", charToRaw("file")), zip_symlink("d/l", dot)))
    )
    for (fmt in names(x)) {
      info <- paste(dot, fmt)
      ex <- file.path(withr::local_tempdir(), "out")
      if (!can_symlink()) {
        expect_error(archive_extract(x[[fmt]], ex, links = TRUE), class = "zuarchive_error_path")
        next
      }
      remove_links_on_exit(file.path(ex, "d/l"))
      written <- archive_extract(x[[fmt]], ex, links = TRUE)
      expect_true(file.path(ex, "d/l") %in% written, info = info)
      expect_symlink(file.path(ex, "d/l"), ".")
      expect_identical(read_bytes(file.path(ex, "d/l/f")), charToRaw("file"), info = info)
    }
  }
})

test_that("a status the R layer has no words for is still a zuarchive_error (#52)", {
  err <- expect_error(abort_status(zuarchive_code("ZUAR_E_ARG")), class = "zuarchive_error")
  expect_null(err[["kind"]])
  expect_error(abort_status(9999L), class = "zuarchive_error")
})


test_that("a native name with bytes above 127 keeps them in the C locale, written and looked up (#49)", {
  skip_on_os("windows")
  # Not enc2utf8()'s "<c3><a9>": the bytes of the name as the file system
  # holds them. The oracle is the archive's bytes themselves, and a
  # lookup by the same native string.
  dir <- withr::local_tempdir()
  src <- file.path(dir, "src")
  dir.create(src)
  name <- "caf\xc3\xa9.txt" # native, as list.files() returns it
  writeBin(charToRaw("e\n"), file.path(src, name))
  want <- c(charToRaw("caf"), as.raw(c(0xc3, 0xa9)), charToRaw(".txt"))
  has <- function(hay, needle) {
    n <- length(needle)
    any(vapply(seq_len(length(hay) - n + 1L), function(i) identical(hay[i:(i + n - 1L)], needle), NA))
  }
  local({
    withr::local_locale(c(LC_CTYPE = "C"))
    for (fmt in c("zip", "tar")) {
      out <- file.path(dir, paste0("o.", fmt))
      files <- list.files(src, full.names = TRUE)
      expect_identical(Encoding(basename(files)), "unknown")
      archive_write(out, files, format = fmt)
      bytes <- read_bytes(out)
      expect_true(has(bytes, want), info = fmt)
      expect_false(has(bytes, charToRaw("<c3>")), info = fmt)
      z <- archive_open(out)
      expect_identical(charToRaw(archive_list(z)$name), want, info = fmt)
      # The same native string finds the member, by every route.
      expect_identical(archive_read(z, name), charToRaw("e\n"), info = fmt)
      got <- raw(0)
      archive_stream(z, name, function(chunk) got <<- c(got, chunk))
      expect_identical(got, charToRaw("e\n"), info = fmt)
      ex <- file.path(dir, paste0("x", fmt))
      written <- archive_extract(z, ex, members = name)
      expect_identical(length(written), 1L, info = fmt)
      expect_identical(list.files(ex), name, info = fmt)
    }
    # A native string that is not UTF-8 either has no UTF-8 form here:
    # refused, never stored as other bytes.
    expect_error(
      archive_write(file.path(dir, "bad.zip"), list.files(src, full.names = TRUE), names = "caf\xe9"),
      class = "zuarchive_error_path"
    )
    expect_false(file.exists(file.path(dir, "bad.zip")))
    expect_error(archive_read(archive_open(file.path(dir, "o.zip")), "caf\xe9"), class = "zuarchive_error_path")
  })
})

test_that("in a Latin-1 locale a native name is converted from Latin-1, and the extracted paths name the files (#49, #51)", {
  skip_on_os("windows")
  latin1 <- c("en_US.ISO8859-1", "en_US.ISO-8859-1", "en_US.iso88591", "de_DE.ISO8859-1")
  ok <- latin1[vapply(latin1, function(l) {
    old <- Sys.getlocale("LC_CTYPE")
    on.exit(Sys.setlocale("LC_CTYPE", old))
    nzchar(suppressWarnings(Sys.setlocale("LC_CTYPE", l)))
  }, NA)]
  skip_if(length(ok) == 0L, "no Latin-1 locale on this system")
  dir <- withr::local_tempdir()
  z <- zip_of(list("dir/caf\u00e9.txt" = charToRaw("e\n"), "plain.txt" = charToRaw("p\n")))
  local({
    withr::local_locale(c(LC_CTYPE = ok[[1]]))
    # A Latin-1 native name: written as its UTF-8 form.
    src <- file.path(dir, "f")
    writeBin(charToRaw("x"), src)
    out <- file.path(dir, "l.zip")
    archive_write(out, src, names = "caf\xe9")
    expect_identical(charToRaw(archive_list(archive_open(out))$name), as.raw(c(0x63, 0x61, 0x66, 0xc3, 0xa9)))
    expect_identical(archive_read(archive_open(out), "caf\xe9"), charToRaw("x"))
    # The extracted paths name the files R's own functions see (#51).
    ex <- file.path(dir, "out")
    r <- archive_extract(z, ex)
    expect_true(all(file.exists(r)))
    expect_identical(unname(sapply(r, function(p) rawToChar(read_bytes(p)))), c("e\n", "p\n"))
  })
  # On disk, the member's UTF-8 bytes, as in every other locale.
  expect_true(file.exists(file.path(dir, "out", "dir", "caf\u00e9.txt")))
})

test_that("in the C locale the extracted paths name the files, without a warning (#51)", {
  skip_on_os("windows")
  dir <- withr::local_tempdir()
  z <- zip_of(list("caf\u00e9.txt" = charToRaw("e\n"), "\u65e5/\u672c.txt" = charToRaw("j\n")))
  local({
    withr::local_locale(c(LC_CTYPE = "C"))
    r <- archive_extract(z, file.path(dir, "out"))
    expect_no_warning(expect_true(all(file.exists(r))))
    expect_identical(read_bytes(r[[1]]), charToRaw("e\n"))
  })
})

test_that("an extraction interrupted mid-file removes the partial file and keeps the rest (#59)", {
  # The output file's interrupt check runs every 8 MiB. The test seam makes
  # the first one raise, which leaves the .Call by the longjmp an
  # interrupt takes: extract_cleanup() must close and remove big.bin.
  # The archive comes from archive_write() (whose bytes test-zip-write.R
  # holds to unzip and bsdtar), not zip_of(): its CRC loop in R over 9 MiB
  # took over 12 minutes under gctorture.
  withr::local_seed(59)
  big <- as.raw(sample.int(256L, 9 * 2^20, replace = TRUE) - 1L)
  src <- withr::local_tempdir()
  writeBin(charToRaw("first"), file.path(src, "a.txt"))
  writeBin(big, file.path(src, "big.bin"))
  writeBin(charToRaw("after"), file.path(src, "c.txt"))
  path <- withr::local_tempfile(fileext = ".zip")
  archive_write(path, file.path(src, c("a.txt", "big.bin", "c.txt")), compression = "stored")
  bytes <- read_bytes(path)
  for (x in list(bytes, path)) {
    exdir <- withr::local_tempdir()
    withr::defer(.Call(zuarchive:::C_zuarchive_test_tick, 0L))
    .Call(zuarchive:::C_zuarchive_test_tick, 1L)
    expect_error(archive_extract(x, exdir), "a tick raised")
    # The member before is whole; the interrupted one and the one after are
    # not there at all.
    expect_identical(tree(exdir), "a.txt")
    expect_identical(read_bytes(file.path(exdir, "a.txt")), charToRaw("first"))
    # Nothing is left in the way: the same exdir takes the rest, and a
    # fresh one takes everything.
    archive_extract(x, exdir, members = c("big.bin", "c.txt"))
    expect_identical(read_bytes(file.path(exdir, "big.bin")), big)
    fresh <- withr::local_tempdir()
    archive_extract(x, fresh)
    expect_identical(tree(fresh), c("a.txt", "big.bin", "c.txt"))
    expect_identical(read_bytes(file.path(fresh, "big.bin")), big)
  }
})

test_that("is_parent_dir() agrees with every parent spelled out, and is linear in depth", {
  withr::local_seed(54)
  # Parts that sort just before and after "/" (0x2F): "-", "." and "0".
  parts <- c("a", "a-", "a.", "a0", "ab", "b", "é", "éa", "-", ".x")
  for (round in 1:200) {
    paths <- vapply(seq_len(sample.int(8L, 1L)), function(i) {
      paste(sample(parts, sample.int(4L, 1L), replace = TRUE), collapse = "/")
    }, "")
    x <- c(paths, sample(parts, 3L))
    expect_identical(
      is_parent_dir(x, paths),
      x %in% naive_parents(paths),
      info = paste(paths, collapse = " | ")
    )
  }
  expect_identical(is_parent_dir(character(0), "a/b"), logical(0))
  expect_identical(is_parent_dir("a", character(0)), FALSE)
  deep <- paste0(strrep("d/", 32767L), "x")
  top <- paste0(strrep("d/", 32766L), "d")
  expect_identical(is_parent_dir(c("d", top, deep, "e"), deep), c(TRUE, TRUE, FALSE, FALSE))
})
