# The archive layer's registered route (#208): zuarchive-r.h's
# zuarchive_api() resolves R_GetCCallable("zukomp", "zuarchive_get_api")
# from a package with only Imports and LinkingTo: zukomp.

test_that("the archive table resolves under zukomp's name, at ABI version 1", {
  got <- archive_api_via_c()
  expect_false(is.null(got))
  expect_identical(got[[1L]], 1)
  expect_identical(got[[3L]], 1)
  # struct_size is at least the header's, or zuarchive_api() returns NULL.
  expect_gt(got[[2L]], 0)
})

test_that("the table reads what archive_read() reads, member for member", {
  dir <- withr::local_tempdir()
  files <- file.path(dir, c("a.txt", "b.bin", "empty"))
  writeLines(c("first", "member"), files[[1L]])
  writeBin(as.raw(0:255), files[[2L]])
  file.create(files[[3L]])
  for (format in c("zip", "tar")) {
    path <- file.path(dir, paste0("probe.", format))
    zukomp::archive_write(path, files, format = format,
                          names = c("a.txt", "sub/b.bin", "empty"))
    bytes <- readBin(path, "raw", file.size(path))

    got <- archive_members_via_c(bytes)

    z <- zukomp::archive_open(path)
    names <- zukomp::archive_list(z)$name
    want <- lapply(names, function(n) zukomp::archive_read(z, n))
    names(want) <- names
    expect_identical(got, want, info = format)
    expect_identical(got[["sub/b.bin"]], as.raw(0:255), info = format)
  }
})
