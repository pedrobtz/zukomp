# Go's archive/tar test files (tests/testthat/fixtures-archive/go-tar/, fetched by
# tools/zuar/fixtures/fetch-go-corpus.sh from go1.25.0, BSD-3-Clause, licence in
# fixtures/go-tar/LICENSE) and the answers Go's own reader_test.go gives
# for them, transcribed from TestReader's `vectors`: each header's Name,
# Typeflag (as zuarchive's `type`), Size, ModTime (seconds and
# nanoseconds since 1970) and Linkname, and the CRC-32 of the bytes where
# Go checks them; or the error Go returns (ErrHeader, which zuarchive
# raises as the class given here).
#
# Where zuarchive answers otherwise, by design (section 7 lists each):
# a sparse file is listed with Go's (expanded) size but `method` "sparse"
# and is not read, so its CRC-32 is not compared; a global pax header is
# not a member; pax-nul-path.tar is `_path` (a NUL in a name), not
# `_malformed`.

gotar_dir <- function(...) test_path("fixtures-archive", "go-tar", ...)

# One expected member. mtime is c(seconds, nanoseconds), Go's
# time.Unix(sec, nsec).
gotar_member <- function(
  name,
  type = "file",
  size = 0,
  mtime = c(0, 0),
  link = "",
  crc = NULL,
  method = "stored"
) {
  list(
    name = name,
    type = type,
    size = size,
    mtime = mtime[[1L]] + mtime[[2L]] / 1e9,
    link = link,
    crc = crc,
    method = method
  )
}

gotar_expected <- function() {
  sparse_map <- "sparse"
  list(
    "gnu.tar" = list(
      gotar_member("small.txt", size = 5, mtime = c(1244428340, 0), crc = "6cbd88fc"),
      gotar_member("small2.txt", size = 11, mtime = c(1244436044, 0), crc = "ddac04b3")
    ),
    "sparse-formats.tar" = list(
      # Typeflag 'S' (old GNU), then three pax sparse versions; zuarchive
      # lists them with their expanded size and does not read them.
      gotar_member("sparse-gnu", size = 200, mtime = c(1392395740, 0), method = sparse_map),
      gotar_member("sparse-posix-0.0", size = 200, mtime = c(1392342187, 0), method = sparse_map),
      gotar_member("sparse-posix-0.1", size = 200, mtime = c(1392340456, 0), method = sparse_map),
      gotar_member("sparse-posix-1.0", size = 200, mtime = c(1392337404, 0), method = sparse_map),
      gotar_member("end", size = 4, mtime = c(1392398319, 0), crc = "8eb179ba")
    ),
    "star.tar" = list(
      gotar_member("small.txt", size = 5, mtime = c(1244592783, 0)),
      gotar_member("small2.txt", size = 11, mtime = c(1244592783, 0))
    ),
    "v7.tar" = list(
      gotar_member("small.txt", size = 5, mtime = c(1244593104, 0)),
      gotar_member("small2.txt", size = 11, mtime = c(1244593104, 0))
    ),
    "pax.tar" = list(
      gotar_member(
        paste0("a/", paste(1:100, collapse = "")),
        size = 7,
        mtime = c(1350244992, 23960108)
      ),
      gotar_member(
        "a/b",
        type = "symlink",
        mtime = c(1350266320, 910238425),
        link = paste(1:100, collapse = "")
      )
    ),
    "pax-bad-hdr-file.tar" = "malformed",
    "pax-bad-mtime-file.tar" = "malformed",
    "pax-pos-size-file.tar" = list(
      gotar_member("foo", size = 999, mtime = c(1442282516, 0), crc = "5fd7e86a")
    ),
    "pax-records.tar" = list(gotar_member("file")),
    "pax-global-records.tar" = list(
      # Go returns the two global headers ('g') as headers of their own;
      # zuarchive checks them and lists the members only.
      gotar_member("file1"),
      gotar_member("file2"),
      gotar_member("file3"),
      gotar_member("file4", mtime = c(1400000000, 0))
    ),
    "nil-uid.tar" = list(
      gotar_member("P1050238.JPG.log", size = 14, mtime = c(1365454838, 0))
    ),
    "xattrs.tar" = list(
      gotar_member("small.txt", size = 5, mtime = c(1386065770, 448252320)),
      gotar_member("small2.txt", size = 11, mtime = c(1386065770, 449252304))
    ),
    "gnu-multi-hdrs.tar" = list(
      gotar_member(
        "GNU2/GNU2/long-path-name",
        type = "symlink",
        link = "GNU4/GNU4/long-linkpath-name"
      )
    ),
    "gnu-incremental.tar" = list(
      # Typeflag 'D', a GNU dump directory: "other" to zuarchive.
      gotar_member("test2/", type = "other", size = 14, mtime = c(1441973427, 0)),
      gotar_member("test2/foo", size = 64, mtime = c(1441973363, 0)),
      gotar_member("test2/sparse", size = 536870912, mtime = c(1441973427, 0), method = sparse_map)
    ),
    "pax-multi-hdrs.tar" = list(
      gotar_member("bar", type = "symlink", link = "PAX4/PAX4/long-linkpath-name")
    ),
    "gnu-long-nul.tar" = list(
      gotar_member("0123456789", mtime = c(1486082191, 0))
    ),
    "gnu-utf8.tar" = list(
      gotar_member(strrep("\u263a\u263b\u2639", 18))
    ),
    "gnu-not-utf8.tar" = list(
      # "hi\x80\x81\x82\x83bye": not UTF-8, so read as ISO 8859-1.
      gotar_member("hi\u0080\u0081\u0082\u0083bye")
    ),
    "pax-nul-xattrs.tar" = "malformed",
    "pax-nul-path.tar" = "path",
    "neg-size.tar" = "malformed",
    "issue10968.tar" = "malformed",
    "issue11169.tar" = "malformed",
    "issue12435.tar" = "malformed",
    "invalid-go17.tar" = list(
      gotar_member(paste0(strrep("a", 97), "/foo"))
    ),
    "ustar-file-devs.tar" = list(gotar_member("file")),
    "gnu-nil-sparse-data.tar" = list(
      gotar_member("sparse.db", size = 1000, method = sparse_map)
    ),
    "gnu-nil-sparse-hole.tar" = list(
      gotar_member("sparse.db", size = 1000, method = sparse_map)
    ),
    "pax-nil-sparse-data.tar" = list(
      gotar_member("sparse.db", size = 1000, method = sparse_map)
    ),
    "pax-nil-sparse-hole.tar" = list(
      gotar_member("sparse.db", size = 1000, method = sparse_map)
    ),
    "trailing-slash.tar" = list(
      gotar_member(strrep("123456789/", 30), type = "directory")
    )
  )
}

# The CRC-32 of a raw vector as Go's test prints it (fmt "%x" of the four
# bytes of the sum): eight lower-case hex digits.
crc32_hex <- function(x) {
  v <- crc32_bytes(x)
  sprintf("%04x%04x", as.integer(v %/% 65536), as.integer(v %% 65536))
}
