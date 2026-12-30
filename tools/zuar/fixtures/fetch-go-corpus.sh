#!/bin/sh
# Fetches Go's archive/zip test files into tests/testthat/fixtures-archive/go/, at
# the tag pinned below, with Go's BSD-3-Clause licence beside them. Run from
# the package root:
#
#   sh tools/zuar/fixtures/fetch-go-corpus.sh
#
# The files are committed; this records where they came from and lets a
# later stage move the pin. The expected values the tests compare with are
# transcribed from the same tag's src/archive/zip/reader_test.go into
# tests/testthat/helper-gocorpus.R. go-no-datadesc-sig.zip is stored by Go
# base64-encoded ("obscured", golang.org/issue/34986) and decoded here.
set -eu

TAG=go1.25.0 # commit 6e676ab2b809d46623acb5988248d95d1eb7939c
BASE="https://raw.githubusercontent.com/golang/go/${TAG}"
OUT=tests/testthat/fixtures-archive/go

FILES="comment-truncated.zip crc32-not-streamed.zip dd.zip dupdir.zip
go-with-datadesc-sig.zip gophercolor16x16.png readme.notzip readme.zip
subdir.zip symlink.zip test-badbase.zip test-baddirsz.zip test-prefix.zip
test-trailing-junk.zip test.zip time-22738.zip time-7zip.zip time-go.zip
time-infozip.zip time-osx.zip time-win7.zip time-winrar.zip time-winzip.zip
unix.zip utf8-7zip.zip utf8-infozip.zip utf8-osx.zip utf8-winrar.zip
utf8-winzip.zip winxp.zip zip64-2.zip zip64.zip"

mkdir -p "$OUT"
curl -fsSL "${BASE}/LICENSE" -o "${OUT}/LICENSE"
for f in $FILES; do
  curl -fsSL "${BASE}/src/archive/zip/testdata/${f}" -o "${OUT}/${f}"
done
curl -fsSL "${BASE}/src/archive/zip/testdata/go-no-datadesc-sig.zip.base64" |
  base64 -d > "${OUT}/go-no-datadesc-sig.zip"
echo "fetched $(ls "$OUT" | wc -l | tr -d ' ') files into ${OUT}"

# Go's archive/tar test files (roadmap Stage 5), at the same tag, into
# tests/testthat/fixtures-archive/go-tar/, with the same licence. The expected
# headers are transcribed from src/archive/tar/reader_test.go into
# tests/testthat/helper-gotar.R. pax-bad-hdr-large.tar.bz2 is not
# fetched: zuarchive reads no bzip2, and decompressed it is a megabyte
# whose point (a pax header declaring more than 1 MiB) test-tar.R builds
# at 1 MiB - 1, 1 MiB and 1 MiB + 1 instead. small.txt and small2.txt are
# the members' sources, not archives.
TAR_OUT=tests/testthat/fixtures-archive/go-tar
TAR_FILES="file-and-dir.tar gnu-incremental.tar gnu-long-nul.tar
gnu-multi-hdrs.tar gnu-nil-sparse-data.tar gnu-nil-sparse-hole.tar
gnu-not-utf8.tar gnu-sparse-big.tar gnu-utf8.tar gnu.tar hardlink.tar
hdr-only.tar invalid-go17.tar issue10968.tar issue11169.tar issue12435.tar
neg-size.tar nil-uid.tar pax-bad-hdr-file.tar pax-bad-mtime-file.tar
pax-global-records.tar pax-multi-hdrs.tar pax-nil-sparse-data.tar
pax-nil-sparse-hole.tar pax-nul-path.tar pax-nul-xattrs.tar pax-path-hdr.tar
pax-pos-size-file.tar pax-records.tar pax-sparse-big.tar pax.tar
sparse-formats.tar star.tar trailing-slash.tar ustar-file-devs.tar
ustar-file-reg.tar ustar.tar v7.tar writer-big-long.tar writer-big.tar
writer.tar xattrs.tar"

mkdir -p "$TAR_OUT"
cp "${OUT}/LICENSE" "${TAR_OUT}/LICENSE"
for f in $TAR_FILES; do
  curl -fsSL "${BASE}/src/archive/tar/testdata/${f}" -o "${TAR_OUT}/${f}"
done
echo "fetched $(ls "$TAR_OUT" | wc -l | tr -d ' ') files into ${TAR_OUT}"
