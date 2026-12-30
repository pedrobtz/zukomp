# Writes the test fixtures under tests/testthat/fixtures-archive/. Run from the
# package root:
#
#   Rscript tools/zuar/fixtures/make-fixtures.R
#
# Every fixture is listed in tests/testthat/fixtures-archive/PROVENANCE with how it
# was made; a new one is added here and there together. Fixtures are tiny
# on purpose: each one exists for one property a test asserts.
#
# Byte layouts built by hand cite the specification they follow, so a
# fixture is checked against the specification, not against zuarchive.

out <- file.path("tests", "testthat", "fixtures-archive")
stopifnot(dir.exists(out))
dir.create(file.path(out, "hostile"), showWarnings = FALSE)

write_fixture <- function(bytes, name, dir = out) {
  writeBin(bytes, file.path(dir, name))
  cat(sprintf("%-28s %6d bytes\n", name, length(bytes)))
}

# The tests' ZIP writer (le16(), le32(), crc32_bytes(), deflate_raw(),
# zip_member(), zip_build()), checked against the zip package in
# test-zipbuild.R. deflate_raw() takes its streams from zuarchive's own
# writer since 2026-12-03 (it used memCompress() before), so the installed
# package is needed, and a DEFLATE fixture regenerated now differs byte for
# byte from the committed one while holding the same data.
library(zukomp)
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

# zip-window.zip: one DEFLATE member, window.txt, 12000 lines "line
# 000001" to "line 012000" (144000 bytes), written by the zip package as
# zip-one.zip is. Larger than tinfl's 32 KiB window several times over, so
# the pull reader's pieces cross the ring's end (roadmap Stage 8); a seed
# of fuzz.yaml's ZIP corpus for the same reason.
local({
  old <- setwd(src)
  on.exit(setwd(old))
  writeLines(sprintf("line %06d", 1:12000), "window.txt")
  Sys.setFileTime("window.txt", as.POSIXct("2026-12-03 00:00:00", tz = "UTC"))
  zip::zip("window.zip", "window.txt", mode = "mirror")
})
write_fixture(readBin(file.path(src, "window.zip"), "raw", 1e6),
              "zip-window.zip")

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

# The hostile corpus, tests/testthat/fixtures-archive/hostile/: each breaks one rule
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

# The traversal corpus, tests/testthat/fixtures-archive/traversal/: each archive is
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

# ---- Compound File read (roadmap Stage 4) ---------------------------------

# The tests' Compound File writer (cfb_build() and the field helpers), from
# zuxlsx's helper-cfb.R, extended to nested storages; test-cfb.R checks
# everything it writes against Python's olefile.
source(file.path("tests", "testthat", "helper-cfbbuild.R"))
dir.create(file.path(out, "cfb"), showWarnings = FALSE)

# v3-tree.cfb and v4-tree.cfb: one tree, written in each version ([MS-CFB]
# 2.2: 512- and 4096-byte sectors), so the two are spec-equivalent inputs.
# Streams of every size class around the mini sector (64 bytes) and the
# cutoff (4096); names with control characters (as Office's
# "\005SummaryInformation"), outside ASCII and outside the BMP (a surrogate
# pair); storages nested six deep, one empty, one with a modified time.
local({
  set.seed(20261203)
  rnd <- function(n) as.raw(sample.int(256, n, replace = TRUE) - 1L)
  tree <- list(
    "WordDocument" = rnd(10000),
    "\001CompObj" = rnd(100),
    "\005SummaryInformation" = rnd(4096),
    "empty" = raw(0),
    "one" = rnd(1),
    "mini63" = rnd(63),
    "mini64" = rnd(64),
    "mini65" = rnd(65),
    "below-cutoff" = rnd(4095),
    "above-cutoff" = rnd(4097),
    "ObjectPool" = cfb_storage(
      mtime = as.POSIXct("2026-12-02 12:34:56", tz = "UTC")
    ),
    "ObjectPool/_1234/\001Ole" = rnd(20),
    "ObjectPool/_1234/Contents" = rnd(5000),
    "Empty storage" = cfb_storage(),
    "\u00dcn\u00efc\u00f6d\u00e9 \u2713" = rnd(10),
    "key \U0001F511" = rnd(7),
    "\u65e5\u672c\u8a9e" = rnd(30),
    "d1/d2/d3/d4/d5/d6/leaf" = rnd(3)
  )
  for (v in 3:4) {
    write_fixture(
      cfb_build(tree, version = v),
      sprintf("v%d-tree.cfb", v),
      dir = file.path(out, "cfb")
    )
  }
})

# The hostile Compound Files, in hostile/: each built by cfb_build() and
# then given one wrong field, named in its comment; test-hostile.R asserts
# the subclass each is refused with, and where the reader refuses it
# (listing, or reading one stream).
local({
  set.seed(20261204)
  rnd <- function(n) as.raw(sample.int(256, n, replace = TRUE) - 1L)
  hostile_cfb <- function(bytes, name) {
    write_fixture(bytes, name, dir = file.path(out, "hostile"))
  }
  # "big": 10200 bytes, 20 regular sectors; "a" (300 bytes) and "b" (200)
  # in the mini stream, a in mini sectors 0-4.
  base <- cfb_build(list(big = rnd(10200), a = rnd(300), b = rnd(200)))
  big <- cfb_entry_at(base, "big")
  start <- cfb_le32(base, big + 0x74)

  # cfb-fat-loop.cfb: big's first sector chains to itself in the FAT.
  hostile_cfb(
    cfb_put32(base, cfb_fat_at(base, start), start),
    "cfb-fat-loop.cfb"
  )
  # cfb-fat-past-eof.cfb: big's second sector is 100000, past the file.
  hostile_cfb(
    cfb_put32(base, cfb_fat_at(base, start + 1), 100000),
    "cfb-fat-past-eof.cfb"
  )
  # cfb-dir-loop.cfb: the directory's sector chains to itself.
  dir <- cfb_le32(base, 0x30)
  hostile_cfb(cfb_put32(base, cfb_fat_at(base, dir), dir), "cfb-dir-loop.cfb")
  # cfb-truncated.cfb: the file cut 100 bytes into big's last sector, so
  # that sector is not whole.
  last <- length(base) / 512 - 1
  hostile_cfb(base[seq_len(last * 512 + 100)], "cfb-truncated.cfb")
  # cfb-minifat-cycle.cfb: a's first mini sector chains to itself.
  hostile_cfb(
    cfb_put32(base, cfb_minifat_at(base, 0), 0),
    "cfb-minifat-cycle.cfb"
  )
  # cfb-minifat-past.cfb: a's first mini sector chains to mini sector
  # 100000, past the mini stream.
  hostile_cfb(
    cfb_put32(base, cfb_minifat_at(base, 0), 100000),
    "cfb-minifat-past.cfb"
  )
  # cfb-mini-short.cfb: the root entry's size (the mini stream's) cut to
  # 320 bytes, so b's mini sectors (5-8) lie past it.
  root <- cfb_entry_at(base, "Root Entry")
  hostile_cfb(cfb_put32(base, root + 0x78, 320), "cfb-mini-short.cfb")
  # cfb-size-chain.cfb: big declares two sectors more than its chain has.
  hostile_cfb(
    cfb_put32(base, big + 0x78, 10200 + 2 * 512),
    "cfb-size-chain.cfb"
  )
  # cfb-size-file.cfb: big declares more bytes than the file holds.
  hostile_cfb(
    cfb_put32(base, big + 0x78, length(base) + 1),
    "cfb-size-file.cfb"
  )
  # cfb-tree-loop.cfb: big's right sibling id is big itself.
  big_id <- cfb_entry_id(base, big)
  hostile_cfb(cfb_put32(base, big + 0x48, big_id), "cfb-tree-loop.cfb")
  # cfb-tree-range.cfb: big's right sibling id is past the directory.
  hostile_cfb(cfb_put32(base, big + 0x48, 5000), "cfb-tree-range.cfb")
  # cfb-tree-root.cfb: big's right sibling is the root entry, id 0.
  hostile_cfb(cfb_put32(base, big + 0x48, 0), "cfb-tree-root.cfb")
  # cfb-duplicate.cfb: b renamed "A", the same name as "a" once
  # upper-cased ([MS-CFB] 2.6.4 compares names that way).
  b <- cfb_entry_at(base, "b")
  dup <- base
  dup[b + 1] <- charToRaw("A")
  hostile_cfb(dup, "cfb-duplicate.cfb")
  # cfb-nul-name.cfb: big's name is "b\0g".
  nul <- base
  nul[big + 3] <- as.raw(0)
  hostile_cfb(nul, "cfb-nul-name.cfb")
  # cfb-slash-name.cfb: big's name is "b/g", which [MS-CFB] 2.6.1
  # forbids and which would read as a path.
  slash <- base
  slash[big + 3] <- charToRaw("/")
  hostile_cfb(slash, "cfb-slash-name.cfb")
  # cfb-byte-order.cfb: the byte order mark is 0xFFFF, not 0xFFFE.
  bom <- base
  bom[0x1D:0x1E] <- as.raw(c(0xFF, 0xFF))
  hostile_cfb(bom, "cfb-byte-order.cfb")
  # cfb-version.cfb: major version 5.
  version <- base
  version[0x1B] <- as.raw(5)
  hostile_cfb(version, "cfb-version.cfb")
  # cfb-root-type.cfb: the first directory entry is a storage, not the
  # root.
  rtype <- base
  rtype[root + 0x43] <- as.raw(1)
  hostile_cfb(rtype, "cfb-root-type.cfb")
  # cfb-fat-count.cfb: the header counts 1000000 FAT sectors.
  hostile_cfb(cfb_put32(base, 0x2C, 1e6), "cfb-fat-count.cfb")

  # cfb-entry-twice.cfb: storage t's child is s's child too, an entry
  # with two parents.
  two <- cfb_build(list("s/x" = rnd(10), "t/y" = rnd(10)))
  x_id <- cfb_entry_id(two, cfb_entry_at(two, "x"))
  hostile_cfb(
    cfb_put32(two, cfb_entry_at(two, "t") + 0x4C, x_id),
    "cfb-entry-twice.cfb"
  )
  # cfb-v4-size-high.cfb: a version 4 stream whose size's high 32 bits
  # are 1 ([MS-CFB] 2.6.3: in version 4 they count), more than the file.
  v4 <- cfb_build(list(s = rnd(100)), version = 4L)
  hostile_cfb(
    cfb_put32(v4, cfb_entry_at(v4, "s") + 0x7C, 1),
    "cfb-v4-size-high.cfb"
  )
})

# cfb/zuxlsx/: zuxlsx's OLE2 fixtures, copied unmodified from
# pedrobtz/zuxlsx@ffcb83de9ce9ea9784057e3a3b15819811cc1c97
# (tests/testthat/fixtures/ole2/, MIT, same maintainer), as design section
# 7 asks. Not regenerated here: two are made by msoffcrypto-tool with a
# random salt. PROVENANCE says how each was made.

# ---- tar (roadmap Stage 5) ------------------------------------------------

# tar/: one tree of files written by the three reference tar writers, which
# test-tar.R reads against utils::untar(). Needs GNU tar (gtar, or a tar
# that is GNU's) and bsdtar on the machine that runs this; the archives are
# committed, so the tests need neither. The tree: a directory, a text file,
# 1500 seeded random bytes (past one block), an empty file, a name of 129
# bytes (past ustar's 100), a non-ASCII name, a symbolic link to the text
# file and a hard link to it. Everything dated 2026-12-02 00:00:00.5 UTC
# (the half second shows in pax mtime records); the symbolic link keeps
# 2026-12-02 00:00:00 UTC, set with touch -h.
dir.create(file.path(out, "tar"), showWarnings = FALSE)
local({
  gnu <- Sys.which("gtar")[[1L]]
  if (!nzchar(gnu)) {
    gnu <- Sys.which("tar")[[1L]]
    stopifnot(any(grepl("GNU tar", system2(gnu, "--version", stdout = TRUE))))
  }
  bsd <- Sys.which("bsdtar")[[1L]]
  stopifnot(nzchar(bsd))
  dest <- normalizePath(file.path(out, "tar"))
  d <- tempfile("zuarchive-tar-")
  dir.create(file.path(d, "tree", "sub"), recursive = TRUE)
  old <- setwd(d)
  on.exit({
    setwd(old)
    unlink(d, recursive = TRUE)
  })
  when <- as.POSIXct("2026-12-02 00:00:00", tz = "UTC") + 0.5
  writeLines("zuarchive tar fixture", "tree/hello.txt")
  set.seed(20261205)
  writeBin(as.raw(sample.int(256, 1500, replace = TRUE) - 1L), "tree/data.bin")
  file.create("tree/empty.txt")
  long <- file.path("tree", "sub", paste0(strrep("n", 116), ".txt"))
  writeLines("long", long)
  writeLines("unicode", enc2native("tree/ünïcode.txt"))
  file.symlink("hello.txt", "tree/link")
  file.link("tree/hello.txt", "tree/hard.txt")
  files <- c(list.files("tree", recursive = TRUE, full.names = TRUE), "tree/sub", "tree")
  Sys.setFileTime(files[files != "tree/link"], when)
  # The link's own time (Sys.setFileTime() follows links).
  withr_tz <- Sys.getenv("TZ")
  Sys.setenv(TZ = "UTC")
  system2("touch", c("-h", "-t", "202612020000.00", "tree/link"))
  Sys.setenv(TZ = withr_tz)

  utils::tar("utils.tar", "tree", tar = "internal", compression = "none")
  gnu_args <- c("--sort=name", "--owner=0", "--group=0", "--numeric-owner")
  system2(gnu, c("--format=gnu", gnu_args, "-cf", "gnu.tar", "tree"))
  system2(gnu, c("--format=pax", gnu_args, "-cf", "gnu-pax.tar", "tree"))
  # COPYFILE_DISABLE and --no-mac-metadata: no AppleDouble "._" members
  # for macOS's extended attributes.
  system2(bsd, c("--uid", "0", "--gid", "0", "--uname", "''", "--gname", "''",
    "--no-mac-metadata", "--no-xattrs", "-cf", "bsdtar.tar", "tree"),
    env = "COPYFILE_DISABLE=1")
  for (f in c("utils.tar", "gnu.tar", "gnu-pax.tar", "bsdtar.tar")) {
    write_fixture(readBin(f, "raw", file.size(f)), f, dir = dest)
  }
})

# The hostile tar archives, in hostile/: each built by
# tests/testthat/helper-tarbuild.R, field by field, to break one rule of
# the ustar or pax format, or of design section 6 for extraction.
# test-hostile.R asserts the subclass each raises.
source(file.path("tests", "testthat", "helper-tarbuild.R"))
local({
  good <- tar_entry("good.txt", "harmless\n")
  hostile_tar <- function(bytes, name) {
    write_fixture(bytes, name, dir = file.path(out, "hostile"))
  }
  # tar-checksum.tar: the header's checksum field is one too high.
  h <- tar_header("a.txt", size = 4)
  sum <- strtoi(rawToChar(h[149:154]), 8L) + 1L
  h[149:154] <- charToRaw(sprintf("%06o", sum))
  hostile_tar(c(good, h, tar_pad(charToRaw("bad\n")), tar_end()), "tar-checksum.tar")
  # tar-size-text.tar: the size field holds "12345678x90", not octal.
  hostile_tar(
    tar_build(good, tar_header("a.txt", size = charToRaw("12345678x90")), tar_pad(raw(10))),
    "tar-size-text.tar"
  )
  # tar-size-overflow.tar: a base-256 size of 2^64 - 1 (eleven 0xFF after
  # the marker byte), past what 63 bits hold.
  hostile_tar(
    tar_build(good, tar_header("a.txt", size = as.raw(c(0x80, rep(0xff, 11))))),
    "tar-size-overflow.tar"
  )
  # tar-size-negative.tar: a base-256 size of -1, all bytes 0xFF.
  hostile_tar(
    tar_build(good, tar_header("a.txt", size = as.raw(rep(0xff, 12)))),
    "tar-size-negative.tar"
  )
  # tar-pax-length.tar: a pax record that says it is 99 bytes long and is
  # 19 ("99 path=evil.txt\n" with its length lying).
  hostile_tar(
    tar_build(good, tar_pax(charToRaw("99 path=evil.txt\n")), tar_entry("a.txt", "x")),
    "tar-pax-length.tar"
  )
  # tar-truncated.tar: the second member declares 2000 bytes and the input
  # ends after 600 of them.
  hostile_tar(
    c(good, tar_header("big.bin", size = 2000), as.raw(rep(0x41, 600))),
    "tar-truncated.tar"
  )
  # tar-longname-orphan.tar: a GNU long name record, then the end.
  hostile_tar(tar_build(good, tar_gnu_long(strrep("x", 120))), "tar-longname-orphan.tar")
  # tar-pax-traversal.tar: a pax path of "../zuarchive-evil.txt" over a
  # harmless ustar name.
  hostile_tar(
    tar_build(good, tar_pax(list(path = "../zuarchive-evil.txt")), tar_entry("innocent.txt", "evil\n")),
    "tar-pax-traversal.tar"
  )
  # tar-duplicate.tar: two members named a.txt.
  hostile_tar(
    tar_build(good, tar_entry("a.txt", "one\n"), tar_entry("a.txt", "two\n")),
    "tar-duplicate.tar"
  )
  # tar-pax-nul-path.tar: a NUL inside a pax path.
  hostile_tar(
    tar_build(good, tar_pax(list(path = as.raw(c(0x61, 0x00, 0x62)))), tar_entry("a.txt", "x")),
    "tar-pax-nul-path.tar"
  )
  # tar-symlink-out.tar: a symbolic link to "../zuarchive-evil.txt", out of
  # the directory extracted into.
  hostile_tar(
    tar_build(good, tar_entry("link", type = "2", link = "../zuarchive-evil.txt")),
    "tar-symlink-out.tar"
  )
  # tar-symlink-absolute.tar: a symbolic link to "/etc/passwd".
  hostile_tar(
    tar_build(good, tar_entry("link", type = "2", link = "/etc/passwd")),
    "tar-symlink-absolute.tar"
  )
  # tar-symlink-through.tar: a link to ".", then a link through it and
  # up: "up" -> "self/..", which climbs out once "self" is followed.
  hostile_tar(
    tar_build(
      good,
      tar_entry("self", type = "2", link = "."),
      tar_entry("up", type = "2", link = "self/../zuarchive-evil.txt")
    ),
    "tar-symlink-through.tar"
  )
  # tar-hardlink-out.tar: a hard link to "/etc/passwd".
  hostile_tar(
    tar_build(good, tar_entry("hard", type = "1", link = "/etc/passwd")),
    "tar-hardlink-out.tar"
  )
  # tar-zero-then-data.tar: one zero block, then a header: an end marker
  # cut in half.
  hostile_tar(c(good, raw(512), tar_entry("a.txt", "x"), tar_end()), "tar-zero-then-data.tar")
})

dir.create(file.path(out, "codecs"), showWarnings = FALSE)
# codecs/hello-gzfile.tar.gz: a tar compressed by R's own gzip writer,
# gzfile() (zlib). Refused as compressed until Stage 6, when it moved from
# hostile/ (as tar-gzip.tar.gz) to codecs/; a second gzip writer beside the
# system's for test-tar.R.
local({
  plain <- tar_build(tar_entry("hello.txt", "zuarchive fixture\n"))
  gz <- tempfile(fileext = ".gz")
  con <- gzfile(gz, "wb")
  writeBin(plain, con)
  close(con)
  write_fixture(readBin(gz, "raw", file.size(gz)), "hello-gzfile.tar.gz", dir = file.path(out, "codecs"))
})

# ---- codecs (roadmap Stage 6) -----------------------------------------------

# codecs/: the Stage 5 reference archives in tar/, each compressed by the
# system's own gzip, zstd and lz4 command-line tools, which test-codecs.R
# reads to the same members as the plain tar (the tools are the oracle; the
# committed bytes are their output, so the tests need none of them).
# gzip -n leaves out the name and time, so the bytes depend on nothing but
# the input; zstd and lz4 write neither. Then, for the rule that members
# and frames that follow one another are one stream (RFC 1952 2.2, RFC 8878
# 3.1, the LZ4 frame format's "General Structure"): gnu.tar cut after its
# fourth block and each half compressed on its own, the two outputs
# concatenated, as `cat a.gz b.gz` makes and gzip -d reads.
# Needs gzip, zstd and lz4 on the machine that runs this.
dir.create(file.path(out, "codecs"), showWarnings = FALSE)
local({
  tools <- c(gzip = "gzip", zstd = "zstd", lz4 = "lz4")
  stopifnot(all(nzchar(Sys.which(tools))))
  ext <- c(gzip = "gz", zstd = "zst", lz4 = "lz4")
  args <- list(gzip = c("-n", "-c"), zstd = c("-q", "-c"), lz4 = c("-q", "-c"))
  compress <- function(bytes, tool) {
    src <- tempfile()
    on.exit(unlink(src))
    writeBin(bytes, src)
    dst <- tempfile()
    on.exit(unlink(dst), add = TRUE)
    system2(tools[[tool]], c(args[[tool]], shQuote(src)), stdout = dst)
    readBin(dst, "raw", file.size(dst))
  }
  dest <- file.path(out, "codecs")
  for (f in c("utils.tar", "gnu.tar", "gnu-pax.tar", "bsdtar.tar")) {
    plain <- readBin(file.path(out, "tar", f), "raw", file.size(file.path(out, "tar", f)))
    for (tool in names(tools)) {
      write_fixture(compress(plain, tool), paste0(f, ".", ext[[tool]]), dir = dest)
    }
  }
  plain <- readBin(file.path(out, "tar", "gnu.tar"), "raw", file.size(file.path(out, "tar", "gnu.tar")))
  cut <- 4L * 512L
  for (tool in names(tools)) {
    write_fixture(
      c(compress(plain[seq_len(cut)], tool), compress(plain[-seq_len(cut)], tool)),
      paste0("gnu-two.tar.", ext[[tool]]),
      dir = dest
    )
  }
})

# codecs/zstd.zip and codecs/zstd-stored.zip: the same three members
# (text, seeded random bytes, an empty file) with method 93, Zstandard
# (APPNOTE.TXT 4.4.5), and stored. No tool on the machine that made them
# writes method 93 (Info-ZIP zip 3.0 has no zstd, 7-Zip was not
# installed), so the archives are built by helper-zipbuild.R, and each
# member's payload is the frame the system's zstd wrote for its bytes:
# the frames are the oracle's, the layout the builder's (checked against
# the zip package in test-zipbuild.R).
local({
  stopifnot(nzchar(Sys.which("zstd")))
  zstd_frame <- function(bytes) {
    src <- tempfile()
    dst <- tempfile()
    on.exit(unlink(c(src, dst)))
    writeBin(bytes, src)
    system2("zstd", c("-q", "-c", shQuote(src)), stdout = dst)
    readBin(dst, "raw", file.size(dst))
  }
  set.seed(20261203)
  data <- list(
    "text.txt" = charToRaw(paste(sprintf("line %04d of a zstd member\n", 1:300), collapse = "")),
    "random.bin" = as.raw(sample.int(256, 1500, replace = TRUE) - 1L),
    "empty.txt" = raw(0)
  )
  zstd <- lapply(names(data), function(n) {
    zip_member(n, data[[n]], payload = zstd_frame(data[[n]]), method = 93)
  })
  stored <- lapply(names(data), function(n) zip_member(n, data[[n]]))
  dest <- file.path(out, "codecs")
  write_fixture(zip_build(zstd), "zstd.zip", dir = dest)
  write_fixture(zip_build(stored), "zstd-stored.zip", dir = dest)
})
