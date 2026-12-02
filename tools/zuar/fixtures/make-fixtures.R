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

write_fixture <- function(bytes, name) {
  writeBin(bytes, file.path(out, name))
  cat(sprintf("%-18s %5d bytes\n", name, length(bytes)))
}

le16 <- function(x) as.raw(c(x %% 256, x %/% 256))
le32 <- function(x) c(le16(x %% 65536), le16(x %/% 65536))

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
    field(sprintf("%011o", as.integer(as.POSIXct("2026-12-02", tz = "UTC"))), 12),
    charToRaw("        "), # checksum, filled in below
    charToRaw("0"),
    raw(100), # linkname
    charToRaw("ustar  "), as.raw(0), # magic and version, OLDGNU_MAGIC
    field("root", 32),
    field("root", 32),
    raw(8), raw(8), # devmajor, devminor
    raw(167) # GNU's atime, ctime, offset, sparse map and padding
  )
  stopifnot(length(header) == 512L)
  sum <- sum(as.integer(header))
  header[149:156] <- c(charToRaw(sprintf("%06o", sum)), as.raw(0), charToRaw(" "))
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
    le16(0x003E), le16(0x0003), le16(0xFFFE), le16(9), le16(6),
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

unlink(src, recursive = TRUE)
