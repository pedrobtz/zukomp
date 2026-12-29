#!/bin/sh
# The archive layer's linking test (from zuarchive, #208; its roadmap
# Stage 7, design section 7), in the shape of tools/check-linking.sh:
# tools/zuarchivelink links the installed libzukomp.a through its own
# ./configure, as zuxlsx will, and never loads zukomp's namespace.
#
#   1. zukomp installs lib${R_ARCH}/libzukomp.a and the archive layer's
#      headers, zuarchive.h and zuarchive-r.h;
#   2. the fixture declares no Imports and no import directive;
#   3. it installs, from scratch, against that one archive;
#   4. on a platform whose nm reads the shared object: the archive layer's
#      code is linked in, not left for the loader, and nothing but
#      R_init_zuarchivelink is exported (no zuar_, zuarchive_, mz_ or
#      zukomp symbol), and tools/zuar/check-symbols.sh audits the archive
#      layer's members of libzukomp.a;
#   5. it reads every member of the ZIP and Compound File fixtures (and a
#      tar, a compressed tar) to the bytes archive_read() gives
#      (tools/zuar/check-linking.R record);
#   6. with zukomp moved off the library path it reads them again
#      (tools/zuar/check-linking.R replay).
#
# Run from the package root:
#
#   sh tools/zuar/check-linking.sh                     installs zukomp itself
#   sh tools/zuar/check-linking.sh --library <dir>     uses the zukomp in <dir>
#
# tools/check-linking.sh runs the second form, with the zukomp it installed,
# on every OS leg (tools/ci/consumer.sh).
set -eu

if [ "${1:-}" = "--library" ]; then
  LIB=${2:?--library needs a directory}
  [ -d "$LIB/zukomp" ] || { echo "FAIL: no zukomp installed in $LIB" >&2; exit 1; }
  WORK=$(dirname "$LIB")/zuar
  rm -rf "$WORK"
  mkdir -p "$WORK"
  own=no
else
  # Relative paths, not mktemp: on Windows the compiler is a native mingw
  # binary that does not understand a Git Bash /tmp path.
  LIB=./.check-linking-zuar/lib
  rm -rf ./.check-linking-zuar
  mkdir -p "$LIB"
  trap 'rm -rf ./.check-linking-zuar' EXIT
  WORK=./.check-linking-zuar
  own=yes
fi
# Absolute from here on, so the fixture's configure, which R CMD INSTALL
# runs in the fixture's own directory, finds this library: Git Bash's
# `pwd -W` gives the Windows form R understands, elsewhere plain `pwd`.
LIB=$(cd "$LIB" && { pwd -W 2>/dev/null || pwd; })
WORK=$(cd "$WORK" && { pwd -W 2>/dev/null || pwd; })
# R_LIBS prepends: testthat and the rest still come from the default
# libraries, and this zukomp shadows any installed one.
export R_LIBS="$LIB"

if [ "$own" = yes ]; then
  echo "==> installing zukomp"
  # --clean too: it cleans before install.libs.R runs, and must leave it the
  # archive (#184).
  R CMD INSTALL --preclean --clean --no-multiarch --library="$LIB" . >/dev/null
fi

echo "==> the static archive and the archive layer's headers are installed"
ZUKOMP_LIB=$(Rscript --vanilla -e 'arch <- .Platform$r_arch; d <- if (nzchar(arch)) system.file("lib", arch, package = "zukomp") else ""; if (!nzchar(d)) d <- system.file("lib", package = "zukomp"); cat(d)')
[ -n "$ZUKOMP_LIB" ] || { echo "FAIL: zukomp installed no lib directory" >&2; exit 1; }
[ -f "$ZUKOMP_LIB/libzukomp.a" ] || { echo "FAIL: libzukomp.a is not installed" >&2; exit 1; }
for f in include/zuarchive.h include/zuarchive-r.h; do
  [ -f "$LIB/zukomp/$f" ] || { echo "FAIL: $f is not installed" >&2; exit 1; }
done

echo "==> the fixture declares no run-time dependency"
if grep -qE '^(Imports|Depends):' tools/zuarchivelink/DESCRIPTION; then
  echo "FAIL: zuarchivelink declares Imports or Depends; it must link, not load" >&2
  exit 1
fi
if grep -qE '^[[:space:]]*(import|importFrom)\(' tools/zuarchivelink/NAMESPACE; then
  echo "FAIL: zuarchivelink imports a namespace; it must link, not load" >&2
  exit 1
fi

# --preclean, so configure and Makevars.in run from scratch.
echo "==> installing the fixture (its configure resolves libzukomp.a)"
R CMD INSTALL --preclean --no-multiarch --library="$LIB" \
  tools/zuarchivelink >/dev/null

so=$(find "$LIB/zuarchivelink/libs" -name 'zuarchivelink.*' | head -1)
case "$(uname -s)" in
  MINGW* | MSYS* | CYGWIN*) windows=yes ;;
  *) windows=no ;;
esac
if [ "$windows" = no ] && command -v nm >/dev/null 2>&1 && [ -n "$so" ] &&
   [ "$(nm "$so" 2>/dev/null | wc -l | tr -d ' ')" != "0" ]; then
  echo "==> the archive layer's code is linked into the fixture, and none of it is exported"
  # Undefined zuar_ symbols would be left for the loader: macOS links
  # package shared objects with -undefined dynamic_lookup, so a dropped
  # PKG_LIBS fails only at load time there.
  u=$(nm -u "$so" 2>/dev/null | grep -cE '_*(zuar_|zuarchive_|mz_|zukomp_)' || true)
  [ "$u" = "0" ] || { echo "FAIL: $u archive-layer or zukomp symbols are undefined in $so" >&2; exit 1; }
  d=$(nm "$so" 2>/dev/null | grep -cE ' [Tt] _*zuar_archive_open_mem$' || true)
  [ "$d" = "1" ] || { echo "FAIL: zuar_archive_open_mem is not linked into $so" >&2; exit 1; }
  sh tools/zuar/check-symbols.sh --package zuarchivelink "$so"
else
  # Windows: R exports from a .def file and mingw nm does not read a PE
  # DLL's export table (tools/zuar/check-symbols.sh says so), and the link
  # is strict, so a dropped PKG_LIBS failed the install above.
  echo "==> skipped the shared object's symbol audit on this platform: $so"
fi
if command -v nm >/dev/null 2>&1 && command -v ar >/dev/null 2>&1; then
  sh tools/zuar/check-symbols.sh --archive "$ZUKOMP_LIB/libzukomp.a" '^zuar_[a-z]+[.]o$'
fi

echo "==> the fixture reads what archive_read() reads"
FIXTURES=$(cd tests/testthat/fixtures-archive && { pwd -W 2>/dev/null || pwd; })
Rscript --vanilla tools/zuar/check-linking.R record "$FIXTURES" "$WORK/bytes.rds"

echo "==> and the same with zukomp uninstalled"
# R_LIBS_USER='-' and an empty R_LIBS_SITE, so a zukomp in the user's own
# library cannot stand in for the one moved away.
mv "$LIB/zukomp" "$LIB/.zukomp-hidden-zuar"
R_LIBS="$LIB" R_LIBS_USER='-' R_LIBS_SITE='' \
  Rscript --vanilla tools/zuar/check-linking.R replay "$FIXTURES" "$WORK/bytes.rds"
mv "$LIB/.zukomp-hidden-zuar" "$LIB/zukomp"

echo "==> libzukomp.a links, reads ZIP and Compound File members, and needs no zukomp at run time"
