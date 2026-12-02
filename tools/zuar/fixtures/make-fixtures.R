# Writes the test fixtures under tests/testthat/fixtures/. Run from the
# package root:
#
#   Rscript tools/fixtures/make-fixtures.R
#
# Every fixture is listed in tests/testthat/fixtures/PROVENANCE with how it
# was made; a new one is added here and there together. Fixtures are tiny
# on purpose: each one exists for one property a test asserts.
#
# Byte layouts built by hand cite the specification they follow, so a
# fixture is checked against the specification, not against zuarchive.

out <- file.path("tests", "testthat", "fixtures")
stopifnot(dir.exists(out))
dir.create(file.path(out, "hostile"), showWarnings = FALSE)

write_fixture <- function(bytes, name, dir = out) {
  writeBin(bytes, file.path(dir, name))
  cat(sprintf("%-28s %6d bytes\n", name, length(bytes)))
}

# The tests' ZIP writer (le16(), le32(), crc32_bytes(), deflate_raw(),
# zip_member(), zip_build()), checked against the zip package in
# test-zipbuild.R.
source(file.path("tests", "testthat", "helper-zipbuild.R"))

# zip-empty.zip: a ZIP archive with no members, which is its end of central
# directory record alone (APPNOTE.TXT 6.3.10, 4.3.16): the signature
# 0x06054b50, then disk numbers, entry counts, central directory size and
# offset, and comment length, all zero.
write_fixture(c(le32(0x06054b50), raw(18)), "zip-empty.zip")

# The member the reference writers below archive: one small text file with
# a fixed modification time.
src <- tempfile("zuarchive-fixtures-")
dir.create(src)
member <- file.path(src, "hello.txt")
writeLines("zuarchive fixture", member)
Sys.setFileTime(member, as.POSIXct("2026-12-02 00:00:00", tz = "UTC"))

# zip-one.zip: written by the reference ZIP writer in the zip package.
local({
  old <- setwd(src)
  on.exit(setwd(old))
  zip::zip("one.zip", "hello.txt", mode = "mirror")
})
write_fixture(readBin(file.path(src, "one.zip"), "raw", 1e4), "zip-one.zip")

# tar-ustar.tar: written by R's own tar writer, which writes POSIX ustar
# ("ustar\0" and version "00" at offset 257).
local({
  old <- setwd(src)
  on.exit(setwd(old))
  utils::tar("one.tar", "hello.txt", tar = "internal", compression = "none")
})
write_fixture(readBin(file.path(src, "one.tar"), "raw", 1e5), "tar-ustar.tar")

# tar-gnu.tar: one member in GNU tar's old format, built from the header
# layout in the GNU tar manual ("Basic Tar Format", struct posix_header with
# OLDGNU_MAGIC "ustar  \0"): name, mode, uid, gid, size and mtime as octal
# strings, typeflag '0', then the checksum, the unsigned byte sum of the
# header with the checksum field taken as eight spaces.
local({
  field <- function(value, width) {
    b <- charToRaw(value)
    c(b, raw(width - length(b)))
  }
  body <- charToRaw("zuarchive fixture\n")
  header <- c(
    field("hello.txt", 100),
    field("0000644", 8),
    field("0000000", 8),
    field("0000000", 8),
    field(sprintf("%011o", length(body)), 12),
    field(
      sprintf("%011o", as.integer(as.POSIXct("2026-12-02", tz = "UTC"))),
      12
    ),
    charToRaw("        "), # checksum, filled in below
    charToRaw("0"),
    raw(100), # linkname
    charToRaw("ustar  "),
    as.raw(0), # magic and version, OLDGNU_MAGIC
    field("root", 32),
    field("root", 32),
    raw(8),
    raw(8), # devmajor, devminor
    raw(167) # GNU's atime, ctime, offset, sparse map and padding
  )
  stopifnot(length(header) == 512L)
  sum <- sum(as.integer(header))
  header[149:156] <- c(
    charToRaw(sprintf("%06o", sum)),
    as.raw(0),
    charToRaw(" ")
  )
  data <- c(body, raw(512 - length(body)))
  write_fixture(c(header, data, raw(1024)), "tar-gnu.tar")
})

# cfb-header.cfb: a version 3 Compound File header alone ([MS-CFB] 2.2):
# signature D0 CF 11 E0 A1 B1 1A E1, a zero CLSID, minor version 0x003E,
# major version 3, byte order 0xFFFE, sector shift 9, mini sector shift 6,
# no FAT sectors, the directory and mini FAT chains at ENDOFCHAIN, and the
# DIFAT array free. Enough for detection; Stage 4 brings real Compound
# Files.
local({
  free <- le32(0xFFFFFFFF)
  end <- le32(0xFFFFFFFE)
  header <- c(
    as.raw(c(0xd0, 0xcf, 0x11, 0xe0, 0xa1, 0xb1, 0x1a, 0xe1)),
    raw(16), # header CLSID
    le16(0x003E),
    le16(0x0003),
    le16(0xFFFE),
    le16(9),
    le16(6),
    raw(6), # reserved
    le32(0), # directory sectors (0 in version 3)
    le32(0), # FAT sectors
    end, # first directory sector
    le32(0), # transaction signature
    le32(4096), # mini stream cutoff
    end, # first mini FAT sector
    le32(0), # mini FAT sectors
    end, # first DIFAT sector
    le32(0), # DIFAT sectors
    rep(free, 109) # DIFAT array
  )
  stopifnot(length(header) == 512L)
  write_fixture(header, "cfb-header.cfb")
})

# random.bin: seeded random bytes that start with no magic number of the
# three formats, checked here against the magic numbers themselves.
local({
  set.seed(20261202)
  bytes <- as.raw(sample.int(256, 1024, replace = TRUE) - 1L)
  stopifnot(
    !identical(bytes[1:2], charToRaw("PK")),
    bytes[1] != as.raw(0xd0),
    !identical(bytes[258:262], charToRaw("ustar"))
  )
  write_fixture(bytes, "random.bin")
})

# ---- ZIP read (roadmap Stage 2) -------------------------------------------

# inst/extdata/hello.zip, the examples' archive: one stored member,
# hello.txt, holding "hello", dated 1980-01-01 (MS-DOS date 0x0021).
write_fixture(
  zip_build(list(zip_member("hello.txt", charToRaw("hello"), dos_date = 33))),
  "hello.zip",
  dir = file.path("inst", "extdata")
)

# The hostile corpus, tests/testthat/fixtures/hostile/: each breaks one rule
# of APPNOTE.TXT, or one limit of design section 6, and test-hostile.R
# asserts the subclass each is refused with. The member they start from:
text <- charToRaw("zuarchive hostile fixture\n")
hostile <- function(bytes, name) {
  write_fixture(bytes, name, dir = file.path(out, "hostile"))
}

# bomb-ratio.zip: a zip bomb with an honest header, 4 MiB of zeros
# DEFLATEd by the zip package at level 9, which reaches about 1028:1, past
# the default max_ratio of 1000. Refused before anything is inflated.
local({
  d <- tempfile("zuarchive-bomb-")
  dir.create(d)
  old <- setwd(d)
  on.exit({
    setwd(old)
    unlink(d, recursive = TRUE)
  })
  writeBin(raw(2^22), "zeros")
  zip::zip("bomb.zip", "zeros", compression_level = 9, mode = "mirror")
  bytes <- readBin("bomb.zip", "raw", file.size("bomb.zip"))
  setwd(old)
  hostile(bytes, "bomb-ratio.zip")
})

# bomb-size.zip: a zip bomb that lies: 64 KiB of zeros DEFLATEd, declared
# as 1000 bytes. Inflating stops at the declared size (_malformed), having
# delivered no more than 1000 bytes.
hostile(
  zip_build(list(zip_member("zeros", raw(65536), "deflate", size = 1000))),
  "bomb-size.zip"
)

# overlap.zip: two central directory entries for one local header, the
# overlapping-member construction of zip bombs (D. Fifield, "A better zip
# bomb", WOOT 2019). Refused as _malformed before anything is inflated.
local({
  a <- zip_member("a.txt", text)
  b <- zip_member("b.txt", text, offset = 0)
  bytes <- zip_build(list(a, b))
  # zip_build() wrote b's local header too; the directory points both
  # entries at a's.
  hostile(bytes, "overlap.zip")
})

# entries.zip: the end of central directory record claims 65535 entries,
# the central directory holds one (APPNOTE.TXT 4.3.16). _malformed.
hostile(
  zip_build(list(zip_member("a.txt", text)), entries = 65535),
  "entries.zip"
)

# truncated-cd.zip: the central directory cut short: the record says it
# is 10 bytes longer than the bytes between its offset and the record.
# _malformed.
local({
  m <- list(zip_member("a.txt", text))
  full <- zip_build(m)
  cd_len <- length(full) - 22 - (30 + 5 + length(text))
  hostile(zip_build(m, cd_size = cd_len + 10), "truncated-cd.zip")
})

# bad-crc.zip: a stored member whose bytes were changed after its CRC-32
# was computed: the first byte of its data flipped. _crc on read.
local({
  m <- zip_member("a.txt", text)
  m$payload[1] <- xor(m$payload[1], as.raw(0x01))
  hostile(zip_build(list(m)), "bad-crc.zip")
})

# zipcrypto.zip: general purpose flag bit 0 set, as a ZipCrypto writer sets
# it (APPNOTE.TXT 4.4.4, 6.1). Listed with encrypted = TRUE; _encrypted on
# read.
hostile(
  zip_build(list(zip_member("secret.txt", text, flags = 0x0001))),
  "zipcrypto.zip"
)

# aes.zip: WinZip AES: method 99 with the AE-x extra field 0x9901 (vendor
# version 2, vendor ID "AE", strength 3, actual method 8), bit 0 not set
# to show method 99 alone is recognised. _encrypted on read.
local({
  aex <- c(le16(0x9901), le16(7), le16(2), charToRaw("AE"), as.raw(3), le16(8))
  hostile(
    zip_build(list(zip_member(
      "secret.txt",
      text,
      method = 99,
      extra = aex,
      local_extra = aex
    ))),
    "aes.zip"
  )
})

# zstd.zip: a member with method 93, Zstandard (APPNOTE.TXT 4.4.5), which
# Stage 6 reads; here, _format on read, never mis-read as stored.
hostile(
  zip_build(list(zip_member("data.bin", text, method = 93))),
  "zstd.zip"
)

# duplicate.zip: two members named a.txt with different bytes. Listed
# twice; _malformed on read, since readers disagree on which one wins.
hostile(
  zip_build(list(
    zip_member("a.txt", charToRaw("first\n")),
    zip_member("a.txt", charToRaw("second\n"))
  )),
  "duplicate.zip"
)

# nul-name.zip: a member name with a NUL byte inside: "a\0b.txt". _path.
hostile(
  zip_build(list(zip_member(
    c(charToRaw("a"), as.raw(0), charToRaw("b.txt")),
    text
  ))),
  "nul-name.zip"
)

# truncated-deflate.zip: a DEFLATE stream cut in half, its sizes saying
# so: it ends before its final block. _malformed on read.
local({
  data <- charToRaw(strrep("zuarchive truncated deflate ", 40))
  z <- deflate_raw(data)
  hostile(
    zip_build(list(zip_member(
      "cut.txt",
      data,
      "deflate",
      payload = z[seq_len(length(z) %/% 2)]
    ))),
    "truncated-deflate.zip"
  )
})

# bad-local.zip: the local header's signature broken (APPNOTE.TXT 4.3.7),
# the central directory intact. Listed; _malformed on read.
local({
  bytes <- zip_build(list(zip_member("a.txt", text)))
  bytes[1] <- as.raw(0x51)
  hostile(bytes, "bad-local.zip")
})

# out-of-bounds.zip: the central directory puts the member's local header
# past the start of the central directory. _malformed.
local({
  m <- zip_member("a.txt", text, offset = 4096)
  hostile(zip_build(list(m)), "out-of-bounds.zip")
})

unlink(src, recursive = TRUE)

# ---- Extraction paths (roadmap Stage 3) ------------------------------------

# The traversal corpus, tests/testthat/fixtures/traversal/: each archive is
# a valid ZIP whose members would, if written as named, land outside the
# directory extracted into, or two of them on one path (design section 6).
# Every one starts with a harmless member, good.txt, so a test can see
# that nothing at all is written, not only the bad member. test-extract.R
# asserts each is refused with zuarchive_error_path and that a listing of
# the directory around exdir is the same before and after.
dir.create(file.path(out, "traversal"), showWarnings = FALSE)
traversal <- function(name, members) {
  good <- zip_member("good.txt", charToRaw("harmless\n"))
  write_fixture(
    zip_build(c(list(good), members)),
    name,
    dir = file.path(out, "traversal")
  )
}
evil <- charToRaw("zuarchive traversal fixture\n")

# dotdot.zip: a ".." component first: "../zuarchive-evil.txt".
traversal("dotdot.zip", list(zip_member("../zuarchive-evil.txt", evil)))

# dotdot-inner.zip: ".." after a directory, climbing past it:
# "a/../../zuarchive-evil.txt".
traversal(
  "dotdot-inner.zip",
  list(zip_member("a/../../zuarchive-evil.txt", evil))
)

# absolute.zip: an absolute path, "/tmp/zuarchive-evil.txt".
traversal("absolute.zip", list(zip_member("/tmp/zuarchive-evil.txt", evil)))

# drive.zip and drive-relative.zip: a Windows drive letter, absolute
# ("C:/zuarchive-evil.txt") and drive-relative ("C:zuarchive-evil.txt").
traversal("drive.zip", list(zip_member("C:/zuarchive-evil.txt", evil)))
traversal("drive-relative.zip", list(zip_member("C:zuarchive-evil.txt", evil)))

# backslash.zip: backslashes as separators, as Windows reads them:
# "..\\zuarchive-evil.txt".
traversal("backslash.zip", list(zip_member("..\\zuarchive-evil.txt", evil)))

# nul-byte.zip: a NUL byte that a C string would end the name at, hiding the
# ".." after it: "good\0/../../zuarchive-evil.txt". Refused when the
# archive is opened.
traversal(
  "nul-byte.zip",
  list(zip_member(
    c(charToRaw("good"), as.raw(0), charToRaw("/../../zuarchive-evil.txt")),
    evil
  ))
)

# duplicate.zip: two members named "a.txt".
traversal(
  "duplicate.zip",
  list(
    zip_member("a.txt", charToRaw("first\n")),
    zip_member("a.txt", charToRaw("second\n"))
  )
)

# duplicate-clean.zip: three names that differ as bytes and are one path
# once "." and empty components go: "a/b.txt", "a//b.txt", "./a/b.txt".
traversal(
  "duplicate-clean.zip",
  list(
    zip_member("a/b.txt", charToRaw("first\n")),
    zip_member("a//b.txt", charToRaw("second\n")),
    zip_member("./a/b.txt", charToRaw("third\n"))
  )
)

# file-dir.zip: a file "a", and a member "a/b.txt" that needs "a" to be a
# directory.
traversal(
  "file-dir.zip",
  list(zip_member("a", evil), zip_member("a/b.txt", evil))
)

# symlink.zip: a Unix symbolic link (version made by 3 << 8, external
# attributes S_IFLNK | 0777 << 16, APPNOTE.TXT 4.4.2, 4.4.15) named "link"
# pointing to "..", then a member written through it.
traversal(
  "symlink.zip",
  list(
    zip_member(
      "link",
      charToRaw(".."),
      made_by = 3 * 256 + 20,
      external = (0xA000 + 0x1FF) * 65536
    ),
    zip_member("link/zuarchive-evil.txt", evil)
  )
)

# windows-device.zip and windows-trailing.zip: names Windows aliases, a
# device ("aux.c", which opens the AUX device) and a trailing dot ("a./b",
# which Windows writes as "a/b"). Refused on Windows only; written as named
# elsewhere.
traversal("windows-device.zip", list(zip_member("aux.c", evil)))
traversal("windows-trailing.zip", list(zip_member("a./b", evil)))
