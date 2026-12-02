#!/bin/sh
# Fetches Go's archive/zip test files into tests/testthat/fixtures/go/, at
# the tag pinned below, with Go's BSD-3-Clause licence beside them. Run from
# the package root:
#
#   sh tools/fixtures/fetch-go-corpus.sh
#
# The files are committed; this records where they came from and lets a
# later stage move the pin. The expected values the tests compare with are
# transcribed from the same tag's src/archive/zip/reader_test.go into
# tests/testthat/helper-gocorpus.R. go-no-datadesc-sig.zip is stored by Go
# base64-encoded ("obscured", golang.org/issue/34986) and decoded here.
set -eu

TAG=go1.25.0 # commit 6e676ab2b809d46623acb5988248d95d1eb7939c
BASE="https://raw.githubusercontent.com/golang/go/${TAG}"
OUT=tests/testthat/fixtures/go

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
