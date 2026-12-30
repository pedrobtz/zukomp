# Go's archive/zip test corpus (tests/testthat/fixtures-archive/go/, fetched by
# tools/zuar/fixtures/fetch-go-corpus.sh from go1.25.0, BSD-3-Clause, licence in
# fixtures/go/LICENSE) and the answers Go's own reader_test.go gives for it,
# transcribed from that file's `tests` table. Each member: its name, its
# type (Go's Mode: ModeDir, ModeSymlink or a plain file), its modification
# time as an instant in UTC (Go's Modified, converted from the zone the
# table writes it in), and its content, inline or as a file of the corpus.

go_dir <- function(...) test_path("fixtures-archive", "go", ...)

go_time <- function(x) as.POSIXct(x, tz = "UTC", format = "%Y-%m-%d %H:%M:%OS")

go_member <- function(name, type, mtime, content = NULL, file = NULL) {
  list(
    name = name,
    type = type,
    mtime = go_time(mtime),
    content = if (!is.null(file)) {
      read_bytes(go_dir(file))
    } else {
      charToRaw(content %||% "")
    }
  )
}

`%||%` <- function(a, b) if (is.null(a)) b else a

go_expected <- function() {
  test_members <- list(
    # 2010-09-05 12:12:01 +10:00 and 15:52:58 +10:00
    go_member(
      "test.txt",
      "file",
      "2010-09-05 02:12:01",
      "This is a test text file.\n"
    ),
    go_member(
      "gophercolor16x16.png",
      "file",
      "2010-09-05 05:52:58",
      file = "gophercolor16x16.png"
    )
  )
  foo_bar <- function(t1, t2) {
    list(
      go_member("foo.txt", "file", t1, "foo\n"),
      go_member("bar.txt", "file", t2, "bar\n")
    )
  }
  hello_dir <- list(
    go_member("hello", "file", "2011-12-08 10:04:24", "world \r\n"),
    go_member("dir/bar", "file", "2011-12-08 10:04:50", "foo \r\n"),
    go_member("dir/empty/", "directory", "2011-12-08 10:08:06", ""),
    go_member("readonly", "file", "2011-12-08 10:06:08", "important \r\n")
  )
  world <- "\u4e16\u754c" # U+4E16 U+754C, "world"
  test_txt_empty <- function(t) list(go_member("test.txt", "file", t, ""))
  list(
    "test.zip" = test_members,
    "test-trailing-junk.zip" = test_members,
    "test-prefix.zip" = test_members,
    # 2012-02-03 19:56:48 -02:00
    "symlink.zip" = list(go_member(
      "symlink",
      "symlink",
      "2012-02-03 21:56:48",
      "../target"
    )),
    "dd.zip" = list(go_member(
      "filename",
      "file",
      "2011-02-02 13:06:20",
      "This is a test textfile.\n"
    )),
    "winxp.zip" = hello_dir,
    "unix.zip" = hello_dir,
    # 2012-03-08 16:59:10 and 16:59:12 -08:00
    "go-no-datadesc-sig.zip" = foo_bar(
      "2012-03-09 00:59:10",
      "2012-03-09 00:59:12"
    ),
    "go-with-datadesc-sig.zip" = foo_bar(
      "1979-11-30 00:00:00",
      "1979-11-30 00:00:00"
    ),
    "crc32-not-streamed.zip" = foo_bar(
      "2012-03-09 00:59:10",
      "2012-03-09 00:59:12"
    ),
    "zip64.zip" = list(go_member(
      "README",
      "file",
      "2012-08-10 14:33:32",
      "This small file is in ZIP64 format.\n"
    )),
    # 2012-08-10 14:33:32 -04:00
    "zip64-2.zip" = list(go_member(
      "README",
      "file",
      "2012-08-10 18:33:32",
      "This small file is in ZIP64 format.\n"
    )),
    # 2017-11-06 13:09:27(.8678625, .867) -08:00
    "utf8-7zip.zip" = list(go_member(
      world,
      "file",
      "2017-11-06 21:09:27.8678625"
    )),
    "utf8-infozip.zip" = list(go_member(world, "file", "2017-11-06 21:09:27")),
    "utf8-osx.zip" = list(go_member(world, "file", "2017-11-06 21:09:27")),
    "utf8-winrar.zip" = list(go_member(
      world,
      "file",
      "2017-11-06 21:09:27.8678625"
    )),
    "utf8-winzip.zip" = list(go_member(
      world,
      "file",
      "2017-11-06 21:09:27.867"
    )),
    # 2017-10-31 21:11:57(.2448179, .244) -07:00
    "time-7zip.zip" = test_txt_empty("2017-11-01 04:11:57.2448179"),
    "time-infozip.zip" = test_txt_empty("2017-11-01 04:11:57"),
    "time-osx.zip" = test_txt_empty("2017-11-01 04:11:57"),
    "time-win7.zip" = test_txt_empty("2017-10-31 21:11:58"),
    "time-winrar.zip" = test_txt_empty("2017-11-01 04:11:57.2448179"),
    "time-winzip.zip" = test_txt_empty("2017-11-01 04:11:57.244"),
    "time-go.zip" = test_txt_empty("2017-11-01 04:11:57"),
    # 1999-12-31 19:00:00 -05:00
    "time-22738.zip" = list(go_member("file", "file", "2000-01-01 00:00:00")),
    "dupdir.zip" = list(
      go_member("a/", "directory", "2021-12-29 00:00:00"),
      go_member("a/b", "file", "2021-12-29 00:00:00"),
      go_member("a/b/", "directory", "2021-12-29 00:00:00"),
      go_member("a/b/c", "file", "2021-12-29 00:00:00")
    )
  )
}

# The corpus files Go's table gives no members for, or refuses, with what
# zuarchive does and why (design section 7, the ZIP read oracle's listed
# differences).
go_other <- c(
  # Go checks no members; read, and compared with the zip package.
  "readme.zip" = "read",
  "subdir.zip" = "read",
  # Go: ErrFormat, the bytes are not a ZIP. zuarchive finds no end of
  # central directory record: _malformed.
  "readme.notzip" = "malformed",
  # Go: ErrFormat, for a second end record hidden before the last one.
  # zuarchive, like miniz and the zip package, uses the last and reads
  # its one member, "FILE".
  "comment-truncated.zip" = "read",
  # Go tolerates a central directory whose size or base offset is wrong;
  # zuarchive, like the zip package, refuses both: _malformed.
  "test-badbase.zip" = "malformed",
  "test-baddirsz.zip" = "malformed"
)

go_zip_files <- function() {
  sort(c(names(go_expected()), names(go_other)))
}
